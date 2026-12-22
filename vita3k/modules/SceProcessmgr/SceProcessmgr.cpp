// Vita3K emulator project
// Copyright (C) 2026 Vita3K team
//
// This program is free software; you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation; either version 2 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License along
// with this program; if not, write to the Free Software Foundation, Inc.,
// 51 Franklin Street, Fifth Floor, Boston, MA 02110-1301 USA.

#include "SceProcessmgr.h"

#include <io/state.h>
#include <kernel/state.h>
#include <rtc/rtc.h>

#include <util/safe_time.h>

#include <util/tracy.h>
TRACY_MODULE_NAME(SceProcessmgr);

template <>
std::string to_debug_str<SceKernelPowerTickType>(const MemState &mem, SceKernelPowerTickType type) {
    switch (type) {
    case SCE_KERNEL_POWER_TICK_DEFAULT: return "SCE_KERNEL_POWER_TICK_DEFAULT";
    case SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND: return "SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND";
    case SCE_KERNEL_POWER_TICK_DISABLE_OLED_OFF: return "SCE_KERNEL_POWER_TICK_DISABLE_OLED_OFF";
    case SCE_KERNEL_POWER_TICK_DISABLE_OLED_DIMMING: return "SCE_KERNEL_POWER_TICK_DISABLE_OLED_DIMMING";
    }
    return std::to_string(type);
}

struct VitaTimeval {
    uint32_t tv_sec;
    uint32_t tv_usec;
};
struct VitaTimezone {
    int tz_minuteswest;
    int tz_dsttime;
};

struct SceKernelLibkernelAddresses {
    SceSize size;
    std::array<Address, LIBKERNEL_ADDRESS_COUNT> addresses;
};
static_assert(sizeof(SceKernelLibkernelAddresses) == 0x1C);

EXPORT(void, _sceKernelExitProcessForUser, SceInt32 status) {
    TRACY_FUNC(_sceKernelExitProcessForUser, status);
    emuenv.kernel.request_process_exit(status);
}

// Writes 0 as the timer registers address, so libkernel reads the process time with the Core calls.
// A future improvement is a page the guest can't read, whose read faults return the live timer.
EXPORT(SceInt32, _sceKernelGetTimer5Reg, Ptr<Address> registers) {
    TRACY_FUNC(_sceKernelGetTimer5Reg, registers);
    const Address none = 0;
    if (!is_valid_addr_len(emuenv.mem, registers.address(), sizeof(none)) || !copy_to_guest(emuenv.mem, registers.address(), &none, sizeof(none)))
        return RET_ERROR(SCE_KERNEL_ERROR_INVALID_MEMORY_ACCESS);
    return SCE_KERNEL_OK;
}

EXPORT(SceInt32, _sceKernelRegisterLibkernelAddresses, Ptr<const SceKernelLibkernelAddresses> addresses) {
    TRACY_FUNC(_sceKernelRegisterLibkernelAddresses, addresses);
    SceKernelLibkernelAddresses given;
    if (!copy_from_guest(emuenv.mem, &given, addresses.address(), sizeof(given)))
        return RET_ERROR(SCE_KERNEL_ERROR_INVALID_MEMORY_ACCESS);
    if (given.size != sizeof(SceKernelLibkernelAddresses))
        return RET_ERROR(SCE_KERNEL_ERROR_INVALID_ARGUMENT);
    KernelState &kernel = emuenv.kernel;
    const std::lock_guard<std::mutex> lock(kernel.mutex);
    for (uint32_t which = 0; which < LIBKERNEL_ADDRESS_COUNT; which++) {
        if (kernel.libkernel_addresses[which] || !given.addresses[which])
            continue;
        kernel.libkernel_addresses[which] = given.addresses[which];
        if (which != LIBKERNEL_PROCESS_TIME_BASE)
            continue;
        const uint64_t start = kernel.process_start;
        if (!is_valid_addr_len(emuenv.mem, given.addresses[which], sizeof(start)) || !copy_to_guest(emuenv.mem, given.addresses[which], &start, sizeof(start))) {
            LOG_ERROR("The process time base {} is not mapped", log_hex(given.addresses[which]));
            break;
        }
    }
    return SCE_KERNEL_OK;
}

EXPORT(int, sceKernelCDialogSessionClose) {
    TRACY_FUNC(sceKernelCDialogSessionClose);
    return UNIMPLEMENTED();
}

EXPORT(int, sceKernelCDialogSetLeaseLimit) {
    TRACY_FUNC(sceKernelCDialogSetLeaseLimit);
    return UNIMPLEMENTED();
}

EXPORT(int, sceKernelCallAbortHandler, uint32_t param1, uint32_t param2) {
    TRACY_FUNC(sceKernelCallAbortHandler, param1, param2);
    return UNIMPLEMENTED();
}

EXPORT(int, sceKernelGetCurrentProcess) {
    TRACY_FUNC(sceKernelGetCurrentProcess);
    return UNIMPLEMENTED();
}

EXPORT(int, sceKernelGetExtraTty) {
    TRACY_FUNC(sceKernelGetExtraTty);
    return UNIMPLEMENTED();
}

EXPORT(int, sceKernelGetProcessName, char *process_name, uint32_t len) {
    TRACY_FUNC(sceKernelGetProcessName, process_name, len);
    if (!process_name || len > 32 || len == 0)
        return RET_ERROR(SCE_KERNEL_ERROR_INVALID_ARGUMENT);
    strncpy(process_name, emuenv.kernel.process_param.get(emuenv.mem)->process_name.get(emuenv.mem), len);
    return 0;
}

EXPORT(Ptr<SceProcessParam>, sceKernelGetProcessParam, void *args) {
    TRACY_FUNC(sceKernelGetProcessParam, args);
    return emuenv.kernel.process_param;
}

EXPORT(SceInt32, sceKernelGetProcessTimeCore, Ptr<SceKernelSysClock> time) {
    TRACY_FUNC(sceKernelGetProcessTimeCore, time);
    const SceKernelSysClock now = emuenv.kernel.process_time();
    if (!is_valid_addr_len(emuenv.mem, time.address(), sizeof(now)) || !copy_to_guest(emuenv.mem, time.address(), &now, sizeof(now)))
        return RET_ERROR(SCE_KERNEL_ERROR_INVALID_MEMORY_ACCESS);
    return SCE_KERNEL_OK;
}

EXPORT(SceUInt32, sceKernelGetProcessTimeLowCore) {
    TRACY_FUNC(sceKernelGetProcessTimeLowCore);
    return static_cast<SceUInt32>(emuenv.kernel.process_time());
}

EXPORT(SceUInt64, sceKernelGetProcessTimeWideCore) {
    TRACY_FUNC(sceKernelGetProcessTimeWideCore);
    return emuenv.kernel.process_time();
}

EXPORT(int, sceKernelGetProcessTitleId, char *title_id, uint32_t len) {
    TRACY_FUNC(sceKernelGetProcessTitleId, title_id, len);
    if (!title_id || len > 32 || len == 0)
        return RET_ERROR(SCE_KERNEL_ERROR_INVALID_ARGUMENT);
    strncpy(title_id, emuenv.io.title_id.c_str(), len);
    return 0;
}

// The process is looked up before the time is copied out, and pid 0 is the caller's process
EXPORT(SceInt32, sceKernelGetRemoteProcessTime, SceUID pid, Ptr<SceKernelSysClock> time) {
    TRACY_FUNC(sceKernelGetRemoteProcessTime, pid, time);
    if (pid != 0 && pid != PROCESS_ID)
        return RET_ERROR(SCE_KERNEL_ERROR_INVALID_PID);
    const SceKernelSysClock now = emuenv.kernel.process_time();
    if (!copy_to_guest(emuenv.mem, time.address(), &now, sizeof(now)))
        return RET_ERROR(SCE_KERNEL_ERROR_INVALID_MEMORY_ACCESS);
    return SCE_KERNEL_OK;
}

EXPORT(int, sceKernelGetStderr) {
    TRACY_FUNC(sceKernelGetStderr);
    return emuenv.io.stdio_fds[2];
}

EXPORT(int, sceKernelGetStdin) {
    TRACY_FUNC(sceKernelGetStdin);
    return emuenv.io.stdio_fds[0];
}

EXPORT(int, sceKernelGetStdout) {
    TRACY_FUNC(sceKernelGetStdout);
    return emuenv.io.stdio_fds[1];
}

EXPORT(int, sceKernelIsCDialogAvailable) {
    TRACY_FUNC(sceKernelIsCDialogAvailable);
    return UNIMPLEMENTED();
}

EXPORT(int, sceKernelIsGameBudget) {
    TRACY_FUNC(sceKernelIsGameBudget);
    return UNIMPLEMENTED();
}

EXPORT(VitaTime, sceKernelLibcClock) {
    TRACY_FUNC(sceKernelLibcClock);
    return static_cast<VitaTime>(emuenv.kernel.process_time());
}

EXPORT(int, sceKernelLibcGettimeofday, VitaTimeval *timeAddr, VitaTimezone *tzAddr) {
    TRACY_FUNC(sceKernelLibcGettimeofday, timeAddr, tzAddr);
    const auto ticks = rtc_get_ticks(emuenv.kernel.base_tick.tick) - RTC_OFFSET;
    if (timeAddr != nullptr) {
        timeAddr->tv_sec = static_cast<std::uint32_t>(ticks / VITA_CLOCKS_PER_SEC);
        timeAddr->tv_usec = ticks % VITA_CLOCKS_PER_SEC;
    }
    if (tzAddr != nullptr) {
        std::time_t t = std::time(nullptr);

        tm localtime_tm = {};

        SAFE_LOCALTIME(&t, &localtime_tm);
        std::time_t lt = mktime(&localtime_tm);
        tzAddr->tz_minuteswest = static_cast<int>((lt - t) / 60);
    }
    return 0;
}

// The days from 1970-01-01 to a day of the proleptic Gregorian calendar, whose month is 1 to 12
static int64_t days_from_civil(int64_t year, int month, int day) {
    year -= month <= 2;
    const int64_t era = (year >= 0 ? year : year - 399) / 400;
    const int64_t year_of_era = year - era * 400;
    const int64_t day_of_year = (153 * (month > 2 ? month - 3 : month + 9) + 2) / 5 + day - 1;
    const int64_t day_of_era = year_of_era * 365 + year_of_era / 4 - year_of_era / 100 + day_of_year;
    return era * 146097 + day_of_era - 719468;
}

// The libc time calls of the Vita keep the full year in tm_year, 1970 and not 70, and count the time
// in UTC on the proleptic Gregorian calendar
static void time_to_tm(int64_t time, VitaTM &tm) {
    int64_t days = time / 86400;
    int64_t secs = time % 86400;
    if (secs < 0) {
        secs += 86400;
        days--;
    }
    tm.tm_sec = static_cast<int>(secs % 60);
    tm.tm_min = static_cast<int>(secs / 60 % 60);
    tm.tm_hour = static_cast<int>(secs / 3600);
    tm.tm_wday = static_cast<int>(((days + 4) % 7 + 7) % 7);

    const int64_t z = days + 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const int64_t day_of_era = z - era * 146097;
    const int64_t year_of_era = (day_of_era - day_of_era / 1460 + day_of_era / 36524 - day_of_era / 146096) / 365;
    const int64_t day_of_year = day_of_era - (365 * year_of_era + year_of_era / 4 - year_of_era / 100);
    const int64_t mp = (5 * day_of_year + 2) / 153;
    const int month = static_cast<int>(mp < 10 ? mp + 3 : mp - 9);
    const int64_t year = year_of_era + era * 400 + (month <= 2);
    tm.tm_mday = static_cast<int>(day_of_year - (153 * mp + 2) / 5 + 1);
    tm.tm_mon = month - 1;
    tm.tm_year = static_cast<int>(year);
    tm.tm_yday = static_cast<int>(days - days_from_civil(year, 1, 1));
    tm.tm_isdst = 0;
}

// Returns 0, and does nothing with a NULL time or tm
EXPORT(int, sceKernelLibcGmtime_r, const VitaTime *time, VitaTM *date) {
    TRACY_FUNC(sceKernelLibcGmtime_r, time, date);
    if (time && date)
        time_to_tm(*time, *date);
    return 0;
}

// Returns 0, and does nothing with a NULL time or tm. The time zone is the host's.
EXPORT(int, sceKernelLibcLocaltime_r, const VitaTime *time, VitaTM *date) {
    TRACY_FUNC(sceKernelLibcLocaltime_r, time, date);
    if (!time || !date)
        return 0;
    const time_t plat_time = *time;
    tm host_tm = {};
    SAFE_LOCALTIME(&plat_time, &host_tm);
    date->tm_sec = host_tm.tm_sec;
    date->tm_min = host_tm.tm_min;
    date->tm_hour = host_tm.tm_hour;
    date->tm_mday = host_tm.tm_mday;
    date->tm_mon = host_tm.tm_mon;
    date->tm_year = host_tm.tm_year + 1900;
    date->tm_wday = host_tm.tm_wday;
    date->tm_yday = host_tm.tm_yday;
    date->tm_isdst = host_tm.tm_isdst;
    return 0;
}

// Takes the date as UTC, with the full year in tm_year, and fields out of their range carried into
// the others. It ignores tm_isdst, writes the date back normalized with the weekday and the day of
// the year, and the low 32 bits of the time. The 8 bytes param_3 points to it fills with zeros.
EXPORT(int, sceKernelLibcMktime, VitaTM *date, VitaTime *time, uint64_t *param_3) {
    TRACY_FUNC(sceKernelLibcMktime, date, time);
    if (!date) {
        return RET_ERROR(SCE_KERNEL_ERROR_INVALID_ARGUMENT);
    }
    int64_t year = date->tm_year + static_cast<int64_t>(date->tm_mon / 12);
    int month = date->tm_mon % 12;
    if (month < 0) {
        month += 12;
        year--;
    }
    const int64_t days = days_from_civil(year, month + 1, 1) + date->tm_mday - 1;
    const int64_t result = days * 86400 + date->tm_hour * int64_t(3600) + date->tm_min * int64_t(60) + date->tm_sec;
    time_to_tm(result, *date);
    if (time)
        *time = static_cast<VitaTime>(result);
    if (param_3)
        *param_3 = 0;
    return 0;
}

EXPORT(VitaTime, sceKernelLibcTime, VitaTime *time) {
    TRACY_FUNC(sceKernelLibcTime, time);
    const auto secs = (rtc_get_ticks(emuenv.kernel.base_tick.tick) - RTC_OFFSET) / VITA_CLOCKS_PER_SEC;

    if (time) {
        *time = static_cast<VitaTime>(secs);
    }

    return static_cast<VitaTime>(secs);
}

EXPORT(int, sceKernelPowerLock) {
    TRACY_FUNC(sceKernelPowerLock);
    return UNIMPLEMENTED();
}

EXPORT(int, sceKernelPowerTick, SceKernelPowerTickType type) {
    TRACY_FUNC(sceKernelPowerTick, type);
    return SCE_KERNEL_OK;
}

EXPORT(int, sceKernelPowerUnlock) {
    TRACY_FUNC(sceKernelPowerUnlock);
    return UNIMPLEMENTED();
}

EXPORT(int, sceKernelRegisterProcessTerminationCallback) {
    TRACY_FUNC(sceKernelRegisterProcessTerminationCallback);
    return UNIMPLEMENTED();
}

EXPORT(int, sceKernelUnregisterProcessTerminationCallback) {
    TRACY_FUNC(sceKernelUnregisterProcessTerminationCallback);
    return UNIMPLEMENTED();
}

EXPORT(int, sceKernelGetMainModuleSdkVersion) {
    TRACY_FUNC(sceKernelGetMainModuleSdkVersion);
    SceProcessParam *process_param = emuenv.kernel.process_param.get(emuenv.mem);
    if (process_param && (process_param->magic == '2PSP') && (process_param->version != 0)) {
        return process_param->fw_version;
    } else {
        return 0;
    }
}
