/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// Commodore's 2031 disk drive: the 1541 with the PET's parallel bus in place of the serial one. The 1541's code is made again for it (drive.h), under
// names of its own. Not with drive.h in the same file

#ifndef CMDR_DRIVE31_H
#define CMDR_DRIVE31_H

#undef DRIVE_IS_2031
#define DRIVE_IS_2031 1
#define Drive Drive31
#define DriveState Drive31State
#define DriveIdle Drive31Idle
#define drivePower drive31Power
#define driveReset drive31Reset
#define driveDisk drive31Disk
#define driveRun drive31Run
#define driveLines drive31Lines
#define drivePulls drive31Pulls
#define driveLight drive31Light
#define driveFlush drive31Flush
#define driveLoaded drive31Loaded
#define driveTalks drive31Talks

#include "../c64/drive.h"

#endif
