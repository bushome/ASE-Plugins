#pragma once

// The API's ICommands.h picks the Ark or Atlas headers by ARK_GAME, which API/ARK/Ark.h defines, so it
// must come before PluginGuards.h.
#include <API/ARK/Ark.h>

#include "PluginGuards.h"

namespace Permissions::Hooks
{
	// The two hooks Permissions installs. Each guard disables its hook when destroyed, so a failed
	// startup or Plugin_Unload removes them without separate bookkeeping.
	struct Installed
	{
		PluginGuards::HookGuard login;
		PluginGuards::HookGuard notify_admin;
	};

	// Installs both hooks. Throws if either fails; the one already installed is removed again.
	[[nodiscard]] Installed Install();
}
