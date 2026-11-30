#pragma once
#include "GakuPlugin.h"
#include "GakuSharedHooks.h"
#include "hooks/HookManager.hpp"

namespace GakumasVR::Hooks {
// Bind once during native activation. Tables and trampolines remain resident.
bool BindHost(const GakuHookService& hooks, const GakuLogService& log);
bool BindSharedHooks(const GakuSharedHooksV1& sharedHooks);
GakuStatus LastHostStatus() noexcept;
GakuStatus FirstHostFailure() noexcept;
}
