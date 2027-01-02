/* Copyright (c) 2026 Magnominus
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

// Commodore's 1571 disk drive: the 1541's code made again with more in it (drive.h), under names of its own, so that the 1541 doesn't pay for any of
// that. Not with drive.h in the same file

#ifndef CMDR_DRIVE71_H
#define CMDR_DRIVE71_H

#undef DRIVE_IS_1571
#define DRIVE_IS_1571 1
#define Drive Drive71
#define DriveState Drive71State
#define DriveIdle Drive71Idle
#define drivePower drive71Power
#define driveReset drive71Reset
#define driveDisk drive71Disk
#define driveRun drive71Run
#define driveLines drive71Lines
#define drivePulls drive71Pulls
#define driveLight drive71Light
#define driveFlush drive71Flush
#define driveLoaded drive71Loaded
#define driveFast drive71Fast
#define driveEdges drive71Edges

#include "../c64/drive.h"

#endif
