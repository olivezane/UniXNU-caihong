// opd2404_wifi_sleep of patches/wifi/WifiNet-awdl.patch against a model of the module: the order of the steps, and every way they can fail.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

enum { NW_M3_AWAKE, NW_M3_SUSPENDED, NW_M3_BUSY };
enum { NW_STA_OFF, NW_STA_IDLE };
struct nw_wifi_status { int state; };
static bool gPower = true;
static unsigned mode, slept, teardown, m3Delay, radioDelay;
static int m3Result, m3Requested = -1, m3State;
static bool restarting, radio = true, linkIsDown;
static int linkDownResult, linkUpResult;
static std::string trace;

static void PE_parse_boot_argn(const char *name, uint32_t *value, size_t) { if (strcmp(name, "opd2404-wifi-sleep")) abort(); *value = mode; }
static void IOSleep(unsigned ms) {
    slept += ms;
    teardown = teardown > ms ? teardown - ms : 0;
    if (radio) radioDelay = radioDelay > ms ? radioDelay - ms : 0;
    if (m3Requested < 0) return;
    if (m3Delay > ms) { m3Delay -= ms; return; }
    m3State = m3Requested ? m3Result : NW_M3_AWAKE;
    m3Requested = -1;
}
template <class... T> static void log(int, const char *, T...) {}
static void disconnect_user() { trace += "leave "; }
static void nw_wifi_power(int on) {
    // The module must not switch the radio while the chip is suspended.
    if (m3State == NW_M3_SUSPENDED) { puts("radio switched in M3"); exit(1); }
    trace += on ? "on " : "off "; radio = on;
}
static void sheng_wifi_wake() {}
static bool nw_wifi_teardown_pending() { return teardown; }
static void nw_wifi_m3_request(int enter) {
    if (enter && (teardown || radio)) { puts("M3 with the radio on"); exit(1); }
    if (linkIsDown) { puts("the chip was asked without a link"); exit(1); }
    trace += enter ? "m3 " : "m0 "; m3Requested = enter; m3State = NW_M3_BUSY;
}
static int nw_wifi_m3_state() { return m3State; }
static void nw_wifi_status_get(nw_wifi_status *st) { st->state = radio && !radioDelay ? NW_STA_IDLE : NW_STA_OFF; }
extern "C" unsigned nw_wifi_restarts(bool *now) { *now = restarting; return 0; }
extern "C" void sheng_wifi_awdl_radio_power(int on) { trace += on ? "awdl1 " : "awdl0 "; }
extern "C" void opd2404_wifi_radio_restarted(void) {
    if (radioDelay) { puts("the daemon was told before the radio was on"); exit(1); }
    trace += "join ";
}
extern "C" int opd2404_wifi_link_sleep(void) {
    if (m3State != NW_M3_SUSPENDED) { puts("the link went before M3"); exit(1); }
    trace += "down "; linkIsDown = !linkDownResult; return linkDownResult;
}
extern "C" int opd2404_wifi_link_wake(void) {
    if (!linkIsDown) { puts("the link is up already"); exit(1); }
    trace += "up "; linkIsDown = linkUpResult < 0; return linkUpResult;
}
#include "sleep.inc"

static int failures;
static void expect(const char *name, const std::string &want, unsigned limit) {
    const bool good = trace == want && slept <= limit;
    printf("%s %s: %s(%u ms)\n", good ? "ok  " : "FAIL", name, trace.c_str(), slept);
    failures += !good;
    trace.clear(); slept = 0;
}

int main(int argc, char **argv) {
    mode = static_cast<unsigned>(atoi(argc > 1 ? argv[1] : "2"));
    if (mode == 0 || mode > 3) {
        opd2404_wifi_sleep(1); opd2404_wifi_sleep(0);
        expect("switched off", "", 0);
        return failures;
    }
    const bool deep = mode >= 2, link = mode == 3;
    const std::string down = "leave off awdl0 ", up = "on awdl1 join ", m3 = link ? "m3 down " : "m3 ", m0 = link ? "up m0 " : "m0 ";
    teardown = 300; m3Delay = 200; m3Result = NW_M3_SUSPENDED;
    opd2404_wifi_sleep(1); expect("sleep", down + (deep ? m3 : ""), 600);
    opd2404_wifi_sleep(1); expect("a second message", "", 0);
    m3Delay = 100; radioDelay = 200; teardown = 0;
    opd2404_wifi_sleep(0); expect("wake", (deep ? m0 : "") + up, 500);
    opd2404_wifi_sleep(0); expect("wake without a sleep", "", 0);

    gPower = false;
    opd2404_wifi_sleep(1); opd2404_wifi_sleep(0); expect("Wi-Fi off", "", 0);
    gPower = true; restarting = true;
    opd2404_wifi_sleep(1); opd2404_wifi_sleep(0); expect("firmware restarting", "", 0);
    restarting = false;

    // The user turned Wi-Fi off between: it stays off, the chip is woken all the same.
    m3Delay = 0; opd2404_wifi_sleep(1); gPower = false; opd2404_wifi_sleep(0);
    expect("turned off meanwhile", down + (deep ? m3 + m0 : ""), 100);
    gPower = true; radio = true;
    if (!deep) return failures;

    teardown = 1u << 30; opd2404_wifi_sleep(1); expect("teardown hangs", down, 2000);
    teardown = 0; opd2404_wifi_sleep(0); expect("wake after it", up, 100);
    m3Result = -5; opd2404_wifi_sleep(1); expect("the firmware refuses", down + "m3 ", 100);
    opd2404_wifi_sleep(0); expect("wake after it", up, 100);
    m3Delay = 1u << 30; opd2404_wifi_sleep(1); expect("no answer", down + "m3 ", 8000);
    m3Delay = 0; opd2404_wifi_sleep(0); expect("wake after it", "m0 " + up, 100);
    radioDelay = 1u << 20; m3Result = NW_M3_SUSPENDED; opd2404_wifi_sleep(1); trace.clear(); slept = 0;
    radioDelay = 2990; opd2404_wifi_sleep(0); expect("a slow radio", m0 + up, 3100);
    if (!link) return failures;

    radioDelay = 0; linkDownResult = -4; opd2404_wifi_sleep(1); expect("the link stays up", down + m3, 100);
    opd2404_wifi_sleep(0); expect("wake after it", "m0 " + up, 100);
    linkDownResult = 0; opd2404_wifi_sleep(1); expect("sleep", down + m3, 100);
    linkUpResult = -1; opd2404_wifi_sleep(0); expect("no link: nothing is asked of the chip", "up ", 0);
    opd2404_wifi_sleep(1); expect("the next sleep finds it off", "", 0);
    linkUpResult = 1; opd2404_wifi_sleep(0); expect("the chip was restarted", m0 + up, 100);
    return failures;
}
