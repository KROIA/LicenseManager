// @file LicenseManager.h
// @brief Main public header for the library.
//
// Include this single header to access the entire public API.
// Add your own public headers inside USER_SECTION 2 so that
// consumers only need `#include "LicenseManager.h"`.
#pragma once

/// USER_SECTION_START 1

/// USER_SECTION_END

#include "LicenseManager_info.h"

/// USER_SECTION_START 2
#include "License.h"
#include "EncryptedConstant.h"
#include "HardwareId.h"
#include "AntiTamper.h"
#include "Tpm.h"
#include "LicenseServer.h"
/// USER_SECTION_END