// SPDX-License-Identifier: BSD-2-Clause-Patent
// Fastboot.app: one tap restarts the tablet into fastboot. It counts down first, so that a wrong tap can be taken back, then asks macOS for an
// ordinary restart: programs may still save. The kernel (package/PadFastboot.inc) writes the mark for fastboot in the last step of it.
#include <CoreFoundation/CoreFoundation.h>
#include <CoreServices/CoreServices.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/sysctl.h>

#define SWITCH "hw.opd2404_restart_to_fastboot"
enum { kSeconds = 5 };

static bool chinese(void)
{
    CFArrayRef languages = CFLocaleCopyPreferredLanguages();
    bool is = languages && CFArrayGetCount(languages) && CFStringHasPrefix(CFArrayGetValueAtIndex(languages, 0), CFSTR("zh"));
    if (languages) CFRelease(languages);
    return is;
}

static void tell(CFStringRef title, CFStringRef text)
{
    CFOptionFlags answer = 0;
    CFUserNotificationDisplayAlert(0, kCFUserNotificationStopAlertLevel, NULL, NULL, NULL, title, text, chinese() ? CFSTR("好") : CFSTR("OK"), NULL, NULL,
                                   &answer);
}

static int wish(int on) { return sysctlbyname(SWITCH, NULL, NULL, &on, sizeof on) ? errno : 0; }

int main(int argc, char **argv)
{
    const bool zh = chinese(), check = argc > 1 && !strcmp(argv[1], "--check");     // --check: says what it finds and restarts nothing
    CFStringRef failed = zh ? CFSTR("不能重启进 fastboot") : CFSTR("Cannot restart into fastboot");
    int state = 0;
    size_t size = sizeof state;
    if (sysctlbyname(SWITCH, &state, &size, NULL, 0)) state = -100;

    AEAddressDesc login = {typeNull, NULL};
    static const char target[] = "com.apple.loginwindow";
    AECreateDesc(typeApplicationBundleID, target, sizeof target - 1, &login);
    if (check) {
        printf("switch %d, permission %d\n", state, (int)AEDeterminePermissionToAutomateTarget(&login, kCoreEventClass, kAERestart, false));
        return state < 0;
    }
    if (state < 0) {
        tell(failed, zh ? CFSTR("当前启动的系统内核没有这个功能。") : CFSTR("The kernel that is running does not offer this."));
        return 1;
    }
    // macOS asks once whether this app may control loginwindow, which does the restart.
    OSStatus status = AEDeterminePermissionToAutomateTarget(&login, kCoreEventClass, kAERestart, true);
    if (status == errAEEventNotPermitted) {
        tell(failed, zh ? CFSTR("请在“系统设置 > 隐私与安全性 > 自动化”里允许 Fastboot 控制 loginwindow，然后再点一次。")
                        : CFSTR("Allow Fastboot to control loginwindow in System Settings > Privacy & Security > Automation, then open it again."));
        return 1;
    }

    CFOptionFlags answer = 0;
    const CFAbsoluteTime begin = CFAbsoluteTimeGetCurrent();
    const SInt32 shown = CFUserNotificationDisplayAlert(kSeconds, kCFUserNotificationNoteAlertLevel, NULL, NULL, NULL,
        zh ? CFSTR("5 秒后重启进 fastboot") : CFSTR("Restarting into fastboot in 5 seconds"),
        zh ? CFSTR("有没保存的文件时，应用会先问你要不要保存。") : CFSTR("Apps with unsaved files ask you first."),
        zh ? CFSTR("立即重启") : CFSTR("Restart Now"), zh ? CFSTR("取消") : CFSTR("Cancel"), NULL, &answer);
    // Both an alert that ran out of time and one that was closed answer "cancel": the clock tells them apart.
    const bool ranOut = (answer & 3) == kCFUserNotificationCancelResponse && CFAbsoluteTimeGetCurrent() - begin > kSeconds - 0.5;
    if (shown || !((answer & 3) == kCFUserNotificationDefaultResponse || ranOut)) return 0;

    const int error = wish(1);
    if (error) {
        tell(failed, error == EPERM ? (zh ? CFSTR("只有管理员账户可以用。") : CFSTR("Only an administrator may do this."))
                                    : (zh ? CFSTR("内核没有接受请求。") : CFSTR("The kernel refused.")));
        return 1;
    }
    AppleEvent event = {typeNull, NULL}, reply = {typeNull, NULL};
    status = AECreateAppleEvent(kCoreEventClass, kAERestart, &login, kAutoGenerateReturnID, kAnyTransactionID, &event);
    if (status == noErr) status = AESendMessage(&event, &reply, kAENoReply, kAEDefaultTimeout);
    if (status != noErr) {
        wish(0);
        CFStringRef text = CFStringCreateWithFormat(NULL, NULL, zh ? CFSTR("系统没有接受重启请求（%d）。") : CFSTR("macOS refused to restart (%d)."), (int)status);
        tell(failed, text);
        return 1;
    }
    return 0;
}
