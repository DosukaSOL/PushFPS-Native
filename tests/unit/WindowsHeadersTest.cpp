// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 DosukaSOL and the PushFPS contributors. Part of PushFPS Native.
// The pure headers after <windows.h>, which turns words such as near, far and small into macros:
// this only has to compile (it did not once, with a variable called `near`).
// Every Windows source of PushFPS Native defines NOMINMAX (min and max as functions, not macros).
#define NOMINMAX
#include <windows.h>

#include "../../src/core/AntiCheat.h"
#include "../../src/core/DepthChooser.h"
#include "../../src/core/Eligibility.h"
#include "../../src/core/InstallIdentity.h"
#include "../../src/core/InstallTransaction.h"
#include "../../src/core/Sha256.h"
#include "../../src/core/SlotOwnership.h"
#include "../../src/core/TrustedGames.h"
#include "../../src/core/UpdateRules.h"
#include "../../src/core/UpdateTransaction.h"
#include "../../src/record/AudioTimeline.h"
#include "../../src/core/GameProfile.h"
#include "../../src/record/RecordFinish.h"
#include "../../src/record/RecordPlan.h"
#include "../../src/core/Pacing.h"
#include "../../src/core/Session.h"
#include "../../src/core/Settings.h"
#include "../../src/core/SteamInfo.h"
#include "../../src/fg/FgReference.h"
#include "../../src/hdr/HdrReference.h"

int main() { return 0; }
