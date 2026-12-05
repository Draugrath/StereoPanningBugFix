#include "Panning.h"
#include "Crossfeed.h"
#include "Settings.h"

namespace Panning
{
	namespace
	{
		struct DSPSettings
		{
			float*        matrix;
			float*        delays;
			std::uint32_t src;
			std::uint32_t dst;
			float         lpfDirect;
			float         lpfReverb;
			float         reverbLevel;
			float         doppler;
			float         angle;
			float         distance;
		};

		using Calculate_t = void (*)(const void*, const void*, const void*, std::uint32_t, DSPSettings*);
		using Initialize_t = void (*)(std::uint32_t, float, void*);
		using CoCreateInstance_t = HRESULT(__stdcall*)(REFCLSID, LPUNKNOWN, DWORD, REFIID, LPVOID*);
		using CreateMasteringVoice_t = HRESULT(__stdcall*)(void*, void**, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t, const void*);
		using GetDeviceDetails_t = HRESULT(__stdcall*)(void*, std::uint32_t, void*);

		constexpr std::uint32_t kCalculateMatrix = 0x1;
		constexpr std::uint32_t kSpeakerStereo = 0x3;
		constexpr float         kSpeedOfSound = 343.5f;
		constexpr std::uint32_t kGameChannels = 6;
		constexpr std::uint32_t kLFE = 3;
		constexpr std::uint32_t kMaxSource = 8;
		constexpr std::size_t   kGetDeviceDetails = 4;
		constexpr std::size_t   kCreateMasteringVoice = 10;

		constexpr GUID kXAudio2{ 0x5a508685, 0xa254, 0x4fba, { 0x9b, 0x82, 0x9a, 0x24, 0xb0, 0x03, 0x06, 0xaf } };
		constexpr GUID kXAudio2Debug{ 0xdb05ea35, 0x0329, 0x4d4b, { 0xa5, 0x3a, 0x6d, 0xea, 0xd0, 0x3d, 0x38, 0x52 } };
		constexpr GUID kIXAudio2{ 0x8bcf1f58, 0x9fe7, 0x4583, { 0x8a, 0xc6, 0xe2, 0xad, 0xc4, 0x65, 0xc8, 0xbb } };
		bool           Same(const GUID& a, const GUID& b) { return std::memcmp(&a, &b, sizeof(GUID)) == 0; }

		Calculate_t                       g_next{ nullptr };
		Calculate_t                       g_real{ nullptr };
		alignas(16) std::array<std::byte, 32> g_stereo{};
		std::atomic<bool>                 g_active{ false };
		CoCreateInstance_t                g_coCreateInstance{ nullptr };
		CreateMasteringVoice_t            g_createMasteringVoice{ nullptr };
		void*                             g_engine{ nullptr };

		std::atomic<std::uint64_t> g_repanned{ 0 };
		std::atomic<std::uint64_t> g_kept{ 0 };
		std::atomic<std::int64_t>  g_lastLog{ 0 };

		void LogSummary()
		{
			if (!Settings::GetSingleton().log) {
				return;
			}
			const auto now = std::chrono::steady_clock::now().time_since_epoch().count();
			auto       last = g_lastLog.load(std::memory_order_relaxed);
			if (now - last < std::chrono::duration_cast<std::chrono::steady_clock::duration>(10s).count() || !g_lastLog.compare_exchange_strong(last, now)) {
				return;
			}
			logger::info("Last 10 s: {} 3D sound updates panned for stereo, {} left as they were", g_repanned.exchange(0), g_kept.exchange(0));
		}

		void CalculateThunk(const void* a_instance, const void* a_listener, const void* a_emitter, std::uint32_t a_flags, DSPSettings* a_dsp)
		{
			g_next(a_instance, a_listener, a_emitter, a_flags, a_dsp);
			if (!g_active.load(std::memory_order_relaxed) || !Settings::GetSingleton().on.load(std::memory_order_relaxed) || !(a_flags & kCalculateMatrix) || !a_dsp || !a_dsp->matrix || !a_listener || !a_emitter) {
				return;
			}
			const auto src = a_dsp->src;
			if (a_dsp->dst != kGameChannels || src == 0 || src > kMaxSource) {
				g_kept.fetch_add(1, std::memory_order_relaxed);
				LogSummary();
				return;
			}
			std::array<float, kMaxSource * 2> stereo{};
			DSPSettings                       pan{};
			pan.matrix = stereo.data();
			pan.src = src;
			pan.dst = 2;
			g_real(g_stereo.data(), a_listener, a_emitter, kCalculateMatrix, &pan);

			constexpr double kFront = 81.0 / 275.0, kCentre = 229.0 / 1100.0, kRearSame = 277.0 / 1100.0, kRearOther = 17.0 / 110.0;
			float* const     m = a_dsp->matrix;
			for (std::uint32_t s = 0; s < src; ++s) {
				const double fl = m[s], fr = m[src + s], c = m[2 * src + s], bl = m[4 * src + s], br = m[5 * src + s];
				const double foldLeft = kFront * fl + kCentre * c + kRearSame * bl + kRearOther * br;
				const double foldRight = kFront * fr + kCentre * c + kRearSame * br + kRearOther * bl;
				const double level = foldLeft * foldLeft + foldRight * foldRight;
				const double left = stereo[s];
				const double right = stereo[src + s];
				const double panned = left * left + right * right;
				if (panned <= 1e-20) {
					continue;
				}
				const double scale = std::sqrt(level / panned) / kFront;
				for (std::uint32_t d = 0; d < kGameChannels; ++d) {
					if (d != kLFE) {
						m[d * src + s] = 0.0f;
					}
				}
				m[s] = static_cast<float>(left * scale);
				m[src + s] = static_cast<float>(right * scale);
			}
			g_repanned.fetch_add(1, std::memory_order_relaxed);
			LogSummary();
		}

		template <class T>
		T PatchSlot(void* a_object, std::size_t a_slot, void* a_thunk)
		{
			auto** vtable = *static_cast<void***>(a_object);
			DWORD  old{};
			VirtualProtect(&vtable[a_slot], sizeof(void*), PAGE_EXECUTE_READWRITE, &old);
			const auto original = reinterpret_cast<T>(vtable[a_slot]);
			vtable[a_slot] = a_thunk;
			VirtualProtect(&vtable[a_slot], sizeof(void*), old, &old);
			return original;
		}

#pragma pack(push, 1)
		struct EffectDescriptor
		{
			::IUnknown*   effect;
			BOOL          initialState;
			std::uint32_t outputChannels;
		};
		struct EffectChain
		{
			std::uint32_t           count;
			const EffectDescriptor* descriptors;
		};
#pragma pack(pop)
		static_assert(sizeof(EffectChain) == 12 && sizeof(EffectDescriptor) == 16);

		using SetEffectChain_t = HRESULT(__stdcall*)(void*, const EffectChain*);
		constexpr std::size_t kSetEffectChain = 2;

		SetEffectChain_t g_setEffectChain{ nullptr };
		void*            g_master{ nullptr };
		std::uint32_t    g_masterChannels{ 0 };

		::IUnknown* WithCrossfeed(const EffectChain* a_given, std::uint32_t a_channels, std::vector<EffectDescriptor>& a_descriptors, EffectChain& a_chain, const EffectChain*& a_out)
		{
			a_out = a_given;
			auto* const crossfeed = Crossfeed::Create();
			if (!crossfeed) {
				return nullptr;
			}
			a_descriptors.clear();
			if (a_given && a_given->count && a_given->descriptors) {
				a_descriptors.assign(a_given->descriptors, a_given->descriptors + a_given->count);
			}
			const std::uint32_t channels = a_descriptors.empty() ? a_channels : a_descriptors.back().outputChannels;
			a_descriptors.push_back({ crossfeed, TRUE, channels });
			a_chain = { static_cast<std::uint32_t>(a_descriptors.size()), a_descriptors.data() };
			a_out = &a_chain;
			return crossfeed;
		}

		HRESULT __stdcall SetEffectChainThunk(void* a_voice, const EffectChain* a_chain)
		{
			if (a_voice != g_master) {
				return g_setEffectChain(a_voice, a_chain);
			}
			std::vector<EffectDescriptor> descriptors;
			EffectChain                   chain{};
			const EffectChain*            use{ nullptr };
			auto* const                   crossfeed = WithCrossfeed(a_chain, g_masterChannels, descriptors, chain, use);
			auto                          result = g_setEffectChain(a_voice, use);
			if (FAILED(result) && crossfeed) {
				logger::error("New master effect chain with the crossfeed failed (0x{:X}); set without it", static_cast<std::uint32_t>(result));
				result = g_setEffectChain(a_voice, a_chain);
			} else if (crossfeed) {
				logger::info("Master effect chain replaced ({} effects): headphone crossfeed kept at the end", a_chain ? a_chain->count : 0);
			}
			if (crossfeed) {
				crossfeed->Release();
			}
			return result;
		}

		HRESULT __stdcall CreateMasteringVoiceThunk(void* a_engine, void** a_voice, std::uint32_t a_channels, std::uint32_t a_rate, std::uint32_t a_flags, std::uint32_t a_device, const void* a_chain)
		{
			std::array<std::byte, 2048> details{};
			const auto                  get = reinterpret_cast<GetDeviceDetails_t>((*static_cast<void***>(a_engine))[kGetDeviceDetails]);
			std::uint16_t               channels{};
			std::uint32_t               mask{};
			const auto                  hr = get(a_engine, a_device, details.data());
			if (SUCCEEDED(hr)) {
				std::memcpy(&channels, details.data() + 1028 + 2, sizeof(channels));
				std::memcpy(&mask, details.data() + 1028 + 20, sizeof(mask));
			}
			const bool on = SUCCEEDED(hr) && channels == 2 && a_channels == kGameChannels;

			std::vector<EffectDescriptor> descriptors;
			EffectChain                   chain{};
			const EffectChain*            use = static_cast<const EffectChain*>(a_chain);
			::IUnknown*                   crossfeed = on ? WithCrossfeed(use, a_channels, descriptors, chain, use) : nullptr;
			auto result = g_createMasteringVoice(a_engine, a_voice, a_channels, a_rate, a_flags, a_device, use);
			if (FAILED(result) && crossfeed) {
				logger::error("Mastering voice with the crossfeed effect failed (0x{:X}); created without it", static_cast<std::uint32_t>(result));
				result = g_createMasteringVoice(a_engine, a_voice, a_channels, a_rate, a_flags, a_device, a_chain);
				crossfeed->Release();
				crossfeed = nullptr;
			}
			if (crossfeed) {
				crossfeed->Release();
			}
			if (FAILED(result)) {
				return result;
			}
			if (crossfeed && a_voice && *a_voice && !g_master) {
				g_master = *a_voice;
				g_masterChannels = a_channels;
				g_setEffectChain = PatchSlot<SetEffectChain_t>(g_master, kSetEffectChain, reinterpret_cast<void*>(SetEffectChainThunk));
			}
			g_active.store(on);
			logger::info("Game mix {} channels, device {} channels (mask 0x{:X}): {}{}", a_channels, channels, mask,
				on ? "3D sounds are panned for stereo" : "nothing changed", crossfeed ? ", headphone crossfeed on" : "");
			return result;
		}

		HRESULT __stdcall CoCreateInstanceThunk(REFCLSID a_clsid, LPUNKNOWN a_outer, DWORD a_context, REFIID a_iid, LPVOID* a_out)
		{
			const auto result = g_coCreateInstance(a_clsid, a_outer, a_context, a_iid, a_out);
			if (SUCCEEDED(result) && a_out && *a_out && !g_engine && (Same(a_clsid, kXAudio2) || Same(a_clsid, kXAudio2Debug)) && Same(a_iid, kIXAudio2)) {
				g_engine = *a_out;
				g_createMasteringVoice = PatchSlot<CreateMasteringVoice_t>(g_engine, kCreateMasteringVoice, reinterpret_cast<void*>(CreateMasteringVoiceThunk));
			}
			return result;
		}
	}

	void Install()
	{
		auto* const x3daudio = GetModuleHandleW(L"X3DAudio1_7.dll");
		g_real = x3daudio ? reinterpret_cast<Calculate_t>(GetProcAddress(x3daudio, "X3DAudioCalculate")) : nullptr;
		const auto initialize = x3daudio ? reinterpret_cast<Initialize_t>(GetProcAddress(x3daudio, "X3DAudioInitialize")) : nullptr;
		if (!g_real || !initialize) {
			logger::error("X3DAudio1_7.dll exports not found, nothing installed");
			return;
		}
		initialize(kSpeakerStereo, kSpeedOfSound, g_stereo.data());

		const auto create = SKSE::PatchIAT(CoCreateInstanceThunk, "ole32.dll", "CoCreateInstance");
		if (!create) {
			logger::error("CoCreateInstance import not found, nothing installed");
			return;
		}
		g_coCreateInstance = reinterpret_cast<CoCreateInstance_t>(create);
		const auto calculate = SKSE::PatchIAT(CalculateThunk, "X3DAudio1_7.dll", "X3DAudioCalculate");
		if (!calculate) {
			SKSE::PatchIAT(create, "ole32.dll", "CoCreateInstance");
			logger::error("X3DAudioCalculate import not found, nothing installed");
			return;
		}
		g_next = reinterpret_cast<Calculate_t>(calculate);
		logger::info("Installed: X3DAudioCalculate and CoCreateInstance imports");
	}
}
