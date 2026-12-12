// ara::core::Initialize / Deinitialize (AUTOSAR SWS Core).
//
// In a production stack the application name comes from the Execution
// Manifest. Here it comes from the VSOMEIP_APPLICATION_NAME environment
// variable, falling back to the process name, and must match an entry in the
// vsomeip JSON configuration (config/...).
#pragma once

#include "ara/core/result.h"

namespace ara::core {

Result<void> Initialize();
Result<void> Deinitialize();

}  // namespace ara::core
