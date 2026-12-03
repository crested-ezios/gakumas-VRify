#pragma once

#include <string>
#include <vector>

namespace GakumasVrI18n {
	const char* ts(const std::string& key);

	// Optional host language polling callback returning kVrMenuLanguage* (1..4),
	// or 0 when unavailable. Driven by gakuloader.language in hosted builds.
	void SetHostLanguageCallback(int (*callback)() noexcept) noexcept;
	bool HasHostLanguage() noexcept;
	int ResolvedMenuLanguage();

	// Every string any menu language can display. The VR menu builds its
	// font atlas from the union so a mid-session language switch cannot
	// fall back to '?' in headset.
	std::vector<std::string> ActiveStrings();
}
