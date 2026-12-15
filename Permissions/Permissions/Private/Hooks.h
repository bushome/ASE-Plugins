#pragma once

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
