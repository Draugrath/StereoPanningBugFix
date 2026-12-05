#include "PCH.h"
#include "Version.h"
#include "Settings.h"
#include "Panning.h"

class PresetKey : public RE::BSTEventSink<RE::InputEvent*>
{
public:
	static PresetKey* GetSingleton()
	{
		static PresetKey instance;
		return &instance;
	}

	RE::BSEventNotifyControl ProcessEvent(RE::InputEvent* const* a_event, RE::BSTEventSource<RE::InputEvent*>*) override
	{
		for (auto* e = a_event ? *a_event : nullptr; e; e = e->next) {
			auto* const button = e->AsButtonEvent();
			if (!button || button->GetDevice() != RE::INPUT_DEVICE::kKeyboard) {
				continue;
			}
			if (button->GetIDCode() == 157) {
				rightCtrl = button->IsPressed();
				continue;
			}
			if (!button->IsDown() || !rightCtrl || button->GetIDCode() != 65) {
				continue;
			}
			auto&     settings = Settings::GetSingleton();
			const int now = !settings.on.load() ? 4 : (settings.livePreset.load() > 0 ? settings.livePreset.load() - 1 : 3);
			const int next = settings.crossfeed ? (now + 1) % 5 : (now == 4 ? 3 : 4);
			if (next == 4) {
				settings.on.store(false);
			} else {
				settings.livePreset.store(next < 3 ? next + 1 : 0);
				settings.on.store(true);
			}
			static constexpr const char* kText[5] = { "Stereo Panning Bug Fix: crossfeed preset 1 Default (700 Hz, 4.5 dB)",
				"Stereo Panning Bug Fix: crossfeed preset 2 Chu Moy (700 Hz, 6 dB)", "Stereo Panning Bug Fix: crossfeed preset 3 Jan Meier (650 Hz, 9.5 dB)",
				"Stereo Panning Bug Fix: on, crossfeed off", "Stereo Panning Bug Fix: off (vanilla)" };
			logger::info("Cycle key: {}", kText[next]);
			Notify(kText[next]);
		}
		return RE::BSEventNotifyControl::kContinue;
	}

private:
	bool rightCtrl{ false };

	static void Notify(const char* a_text)
	{
		SKSE::GetTaskInterface()->AddTask([a_text] {
			if (auto* vm = RE::BSScript::Internal::VirtualMachine::GetSingleton()) {
				RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> none;
				vm->DispatchStaticCall("Debug", "Notification", RE::MakeFunctionArguments(RE::BSFixedString(a_text)), none);
			}
		});
	}
};

#include <spdlog/sinks/basic_file_sink.h>

void InitializeLog()
{
	auto path = logger::log_directory();
	if (!path) {
		return;
	}

	*path /= std::format("{}.log", Plugin::NAME);
	auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(path->string(), true);
	auto log = std::make_shared<spdlog::logger>("global log", std::move(sink));

	log->set_level(spdlog::level::info);
	log->flush_on(spdlog::level::info);

	spdlog::set_default_logger(std::move(log));
	spdlog::set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%l] %v");
}

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
	InitializeLog();
	SKSE::Init(a_skse);
	logger::info("Loaded v{}.{}.{} | {} {}",
		Plugin::VERSION.major(),
		Plugin::VERSION.minor(),
		Plugin::VERSION.patch(),
		REL::Module::IsAE() ? "AE" : "SE",
		REL::Module::get().version().string("."));

	Settings::GetSingleton().Load();
	if (Settings::GetSingleton().enabled) {
		Panning::Install();
		SKSE::GetMessagingInterface()->RegisterListener([](SKSE::MessagingInterface::Message* a_message) {
			if (a_message->type == SKSE::MessagingInterface::kInputLoaded) {
				RE::BSInputDeviceManager::GetSingleton()->AddEventSink<RE::InputEvent*>(PresetKey::GetSingleton());
			}
		});
	}

	return true;
}
