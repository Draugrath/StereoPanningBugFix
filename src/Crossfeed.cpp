#include "Crossfeed.h"
#include "Settings.h"

namespace Crossfeed
{
	namespace
	{
#pragma pack(push, 1)
		struct Registration
		{
			CLSID         clsid;
			wchar_t       name[256];
			wchar_t       copyright[256];
			std::uint32_t major, minor, flags, minIn, maxIn, minOut, maxOut;
		};
		struct LockBuffer
		{
			const WAVEFORMATEX* format;
			std::uint32_t       maxFrames;
		};
		struct ProcessBuffer
		{
			void*         buffer;
			std::uint32_t flags;
			std::uint32_t frames;
		};
#pragma pack(pop)
		static_assert(sizeof(LockBuffer) == 12 && sizeof(ProcessBuffer) == 16);
		constexpr std::uint32_t kSilent = 0, kValid = 1;
		constexpr std::uint32_t kFlags = 0x1 | 0x2 | 0x4 | 0x8 | 0x10 | 0x20;
		constexpr GUID          kIXAPO{ 0xA90BC001, 0xE897, 0xE897, { 0x55, 0xE4, 0x9E, 0x47, 0x00, 0x00, 0x00, 0x00 } };
		constexpr GUID          kClsid{ 0x5d2a7b31, 0x8c1e, 0x4f60, { 0x9a, 0x4b, 0x2e, 0x61, 0xd3, 0x70, 0x15, 0xc8 } };

		struct Preset
		{
			double cut;
			double level;
		};
		constexpr std::array<Preset, 3> kPresets{ { { 700.0, 4.5 }, { 700.0, 6.0 }, { 650.0, 9.5 } } };

		constexpr double kFront = 81.0 / 275.0, kCentre = 229.0 / 1100.0, kLfe = 1.0 / 11.0, kRearSame = 277.0 / 1100.0, kRearOther = 17.0 / 110.0;

		class Effect final
		{
		public:
			virtual HRESULT __stdcall QueryInterface(REFIID a_iid, void** a_out)
			{
				if (!a_out) {
					return E_POINTER;
				}
				if (std::memcmp(&a_iid, &__uuidof(::IUnknown), sizeof(GUID)) == 0 || std::memcmp(&a_iid, &kIXAPO, sizeof(GUID)) == 0) {
					*a_out = this;
					AddRef();
					return S_OK;
				}
				*a_out = nullptr;
				return E_NOINTERFACE;
			}
			virtual ULONG __stdcall AddRef() { return ++refs; }
			virtual ULONG __stdcall Release()
			{
				const auto left = --refs;
				if (left == 0) {
					delete this;
				}
				return left;
			}
			virtual HRESULT __stdcall GetRegistrationProperties(Registration** a_out)
			{
				if (!a_out) {
					return E_POINTER;
				}
				auto* r = static_cast<Registration*>(CoTaskMemAlloc(sizeof(Registration)));
				if (!r) {
					return E_OUTOFMEMORY;
				}
				*r = Registration{};
				r->clsid = kClsid;
				wcscpy_s(r->name, L"Stereo Panning Bug Fix crossfeed");
				wcscpy_s(r->copyright, L"bs2b (c) 2005 Boris Mikhaylov, MIT");
				r->major = 1;
				r->flags = kFlags;
				r->minIn = r->maxIn = r->minOut = r->maxOut = 1;
				*a_out = r;
				return S_OK;
			}
			virtual HRESULT __stdcall IsInputFormatSupported(const WAVEFORMATEX*, const WAVEFORMATEX* a_requested, WAVEFORMATEX** a_supported)
			{
				if (a_supported) {
					*a_supported = nullptr;
				}
				return a_requested ? S_OK : E_POINTER;
			}
			virtual HRESULT __stdcall IsOutputFormatSupported(const WAVEFORMATEX*, const WAVEFORMATEX* a_requested, WAVEFORMATEX** a_supported)
			{
				if (a_supported) {
					*a_supported = nullptr;
				}
				return a_requested ? S_OK : E_POINTER;
			}
			virtual HRESULT __stdcall Initialize(const void*, std::uint32_t) { return S_OK; }
			virtual void __stdcall Reset() { state = {}; }
			virtual HRESULT __stdcall LockForProcess(std::uint32_t a_inCount, const LockBuffer* a_in, std::uint32_t, const LockBuffer*)
			{
				const WAVEFORMATEX* f = a_inCount && a_in ? a_in->format : nullptr;
				working = f && f->nChannels == 6 && f->wBitsPerSample == 32 && f->nSamplesPerSec > 0;
				if (working) {
					rate = f->nSamplesPerSec;
					applied = Settings::GetSingleton().livePreset.load();
					Setup(rate, applied < 1 ? 1 : applied);
				}
				logger::info("Crossfeed: mix {} channels, {} Hz, {} bit: {}", f ? f->nChannels : 0, f ? f->nSamplesPerSec : 0, f ? f->wBitsPerSample : 0,
					working ? "crossfeed on" : "passed through (not 6 channels of float)");
				state = {};
				return S_OK;
			}
			virtual void __stdcall UnlockForProcess() {}
			virtual void __stdcall Process(std::uint32_t a_inCount, const ProcessBuffer* a_in, std::uint32_t, ProcessBuffer* a_out, BOOL a_enabled)
			{
				if (!a_inCount || !a_in) {
					return;
				}
				auto* out = a_out ? a_out : const_cast<ProcessBuffer*>(a_in);
				const int  want = Settings::GetSingleton().livePreset.load(std::memory_order_relaxed);
				const bool run = working && a_enabled && want > 0 && Settings::GetSingleton().on.load(std::memory_order_relaxed);
				out->frames = a_in->frames;
				if (!run || !a_in->buffer) {
					applied = 0;
					out->flags = a_in->flags;
					return;
				}
				if (want != applied) {
					Setup(rate, want);
					state = {};
					applied = want;
				}
				auto* const s = static_cast<float*>(a_in->buffer);
				if (a_in->flags == kSilent) {
					if (std::fabs(state.lo[0]) + std::fabs(state.lo[1]) + std::fabs(state.hi[0]) + std::fabs(state.hi[1]) < 1e-9) {
						out->flags = kSilent;
						return;
					}
					std::fill_n(s, std::size_t(a_in->frames) * 6, 0.0f);
				}
				for (std::uint32_t i = 0; i < a_in->frames; ++i) {
					float* const f = s + std::size_t(i) * 6;
					const double l = kFront * f[0] + kCentre * f[2] + kLfe * f[3] + kRearSame * f[4] + kRearOther * f[5];
					const double r = kFront * f[1] + kCentre * f[2] + kLfe * f[3] + kRearSame * f[5] + kRearOther * f[4];
					state.lo[0] = a0Lo * l + b1Lo * state.lo[0];
					state.lo[1] = a0Lo * r + b1Lo * state.lo[1];
					state.hi[0] = a0Hi * l + a1Hi * state.asis[0] + b1Hi * state.hi[0];
					state.hi[1] = a0Hi * r + a1Hi * state.asis[1] + b1Hi * state.hi[1];
					state.asis[0] = l;
					state.asis[1] = r;
					f[0] = static_cast<float>((state.hi[0] + state.lo[1]) * gain / kFront);
					f[1] = static_cast<float>((state.hi[1] + state.lo[0]) * gain / kFront);
					f[2] = f[3] = f[4] = f[5] = 0.0f;
				}
				out->flags = kValid;
			}
			virtual std::uint32_t __stdcall CalcInputFrames(std::uint32_t a_frames) { return a_frames; }
			virtual std::uint32_t __stdcall CalcOutputFrames(std::uint32_t a_frames) { return a_frames; }

		private:
			void Setup(double a_rate, int a_preset)
			{
				const auto&  p = kPresets[std::clamp(a_preset, 1, 3) - 1];
				const double gbLo = p.level * -5.0 / 6.0 - 3.0;
				const double gbHi = p.level / 6.0 - 3.0;
				const double gLo = std::pow(10.0, gbLo / 20.0);
				const double gHi = 1.0 - std::pow(10.0, gbHi / 20.0);
				const double cutHi = p.cut * std::pow(2.0, (gbLo - 20.0 * std::log10(gHi)) / 12.0);
				constexpr double kPi = 3.14159265358979323846;
				double           x = std::exp(-2.0 * kPi * p.cut / a_rate);
				b1Lo = x;
				a0Lo = gLo * (1.0 - x);
				x = std::exp(-2.0 * kPi * cutHi / a_rate);
				b1Hi = x;
				a0Hi = 1.0 - gHi * (1.0 - x);
				a1Hi = -x;
				gain = 1.0 / (1.0 - gHi + gLo);
				logger::info("Crossfeed: preset {} ({:.0f} Hz, {:.1f} dB)", std::clamp(a_preset, 1, 3), p.cut, p.level);
			}

			struct State
			{
				double asis[2]{}, lo[2]{}, hi[2]{};
			};
			std::atomic<ULONG> refs{ 1 };
			bool               working{ false };
			double             rate{ 48000 };
			int                applied{ 0 };
			State              state{};
			double             a0Lo{ 0 }, b1Lo{ 0 }, a0Hi{ 1 }, a1Hi{ 0 }, b1Hi{ 0 }, gain{ 1 };
		};
	}

	::IUnknown* Create()
	{
		if (!Settings::GetSingleton().crossfeed) {
			return nullptr;
		}
		return reinterpret_cast<::IUnknown*>(new Effect());
	}
}
