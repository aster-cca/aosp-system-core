/*
 * Copyright (C) 2018 The Android Open Source Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include "builtins.h"
#include "first_stage_init.h"
#include "init.h"
#include "selinux.h"
#include "subcontext.h"
#include "ueventd.h"

#define STR(s) #s
#define FLUSH __asm__ volatile("ISB");

#define BENCH_EV(marker) __asm__ volatile("MOV XZR, " STR(marker))

#define BENCH_START(marker) \
FLUSH; BENCH_EV(marker)

#define BENCH_STOP(marker) \
__asm__ volatile("MOV XZR, " STR(marker)); FLUSH


/*
 * flow:
 * bl1_start ... stop
 * bl2_start ... stop
 * bl31_start ... rmm init start ... rmm init stop ... bl31_stop
 * bl31 loads kernel: ns_kernel start ... somewhere in kernel stop
 * 
 * total tfa: bl1_start ... bl31_end
*/

/*
markers: 
"__asm__ volatile (
        ""movz xzr, #0x1010\n""
    );"
"__asm__ volatile (
        ""movz xzr, #0x1011\n""
    );"

start markers: 0x2000 - 0x2FFF
stop markers: 0x3000 - 0x3FFF    

bl1 start/stop: 0x100
bl2 start/stop: 0x101
bl31 start/ rmm init: 0x102
rmm init start/ stop: 0x103
rmm init stop/ bl31 end: 0x104
ns kernel start/ somewhere in kernel: 0x105 
*/


#define SYSINIT_STG1_START               BENCH_EV(0x4920)
#define SYSINIT_STG1_END                 BENCH_EV (0x4921)

#define SYSINIT_STG2_START               BENCH_EV(0x4922)
#define SYSINIT_STG2_END                 BENCH_EV (0x4923)

#define SYSINIT_SEL_START               BENCH_EV(0x4924)
#define SYSINIT_SEL_END                 BENCH_EV (0x4925)

#define SYSINIT_SUBCONTEXT_START        BENCH_EV(0x4926)
#define SYSINIT_SUBCONTEXT_END          BENCH_EV (0x4927)


#include <android-base/logging.h>

#if __has_feature(address_sanitizer)
#include <sanitizer/asan_interface.h>
#elif __has_feature(hwaddress_sanitizer)
#include <sanitizer/hwasan_interface.h>
#endif

#if __has_feature(address_sanitizer) || __has_feature(hwaddress_sanitizer)
// Load asan.options if it exists since these are not yet in the environment.
// Always ensure detect_container_overflow=0 as there are false positives with this check.
// Always ensure abort_on_error=1 to ensure we reboot to bootloader for development builds.
extern "C" const char* __asan_default_options() {
    return "include_if_exists=/system/asan.options:detect_container_overflow=0:abort_on_error=1";
}

__attribute__((no_sanitize("address", "memory", "thread", "undefined"))) extern "C" void
__sanitizer_report_error_summary(const char* summary) {
    LOG(ERROR) << "Init (error summary): " << summary;
}

__attribute__((no_sanitize("address", "memory", "thread", "undefined"))) static void
AsanReportCallback(const char* str) {
    LOG(ERROR) << "Init: " << str;
}
#endif

using namespace android::init;

int main(int argc, char** argv) {
    int ret = 0;
#if __has_feature(address_sanitizer)
    __asan_set_error_report_callback(AsanReportCallback);
#elif __has_feature(hwaddress_sanitizer)
    __hwasan_set_error_report_callback(AsanReportCallback);
#endif
    // Boost prio which will be restored later
    setpriority(PRIO_PROCESS, 0, -20);
    if (!strcmp(basename(argv[0]), "ueventd")) {
        return ueventd_main(argc, argv);
    }

    if (argc > 1) {
        if (!strcmp(argv[1], "subcontext")) {
            android::base::InitLogging(argv, &android::base::KernelLogger);
            const BuiltinFunctionMap& function_map = GetBuiltinFunctionMap();

            SYSINIT_SUBCONTEXT_START;
            ret = SubcontextMain(argc, argv, &function_map);
            SYSINIT_SUBCONTEXT_END; 
            return ret;
        }

        if (!strcmp(argv[1], "selinux_setup")) {
            SYSINIT_SEL_START;
            ret = SetupSelinux(argv);
            SYSINIT_SEL_END;
            return ret;
        }

        if (!strcmp(argv[1], "second_stage")) {
            SYSINIT_STG2_START;
            ret = SecondStageMain(argc, argv);
            SYSINIT_STG2_END;
            return ret;
        }
    }
    SYSINIT_STG1_START;
    ret = FirstStageMain(argc, argv);
    SYSINIT_STG1_END;
    return ret;
}
