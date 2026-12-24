#!/usr/bin/perl
# screen_on_log.pl SECONDS: writes to /tmp/screen_on.log what happens when the screen goes off and on: frames shown, panel, backlight and touch
# firmware, with the time in ms since the last change of the screen. Reads only; works as a normal user.
use strict; use Time::HiRes qw(time sleep);
my $end = time + ($ARGV[0] || 600); my ($was, $t0, $last) = (-1, time, '');
open(my $f, '>', '/tmp/screen_on.log') or die; select((select($f), $| = 1)[0]);
my @names = map { "hw.opd2404_$_" } qw(display_sleep dpu_regs input_status backlight_status buttons_status);
while (time < $end) {
    my $r = `sysctl -n @names 2>/dev/null`; my $now = time;
    my ($off) = $r =~ /^(\d)/; $off = -1 unless defined $off;
    if ($off != $was) { printf $f "%s screen %s\n", scalar localtime, $off ? 'OFF' : 'ON'; $t0 = $now; $was = $off; }
    my @v;
    push @v, "frames=$1" if $r =~ /flip=\(st=\d+ sub=\d+ lat=(\d+)/;
    push @v, "val=$1 kick=$2" if $r =~ /SWAP_STAT: val=(\d+) kick=(\d+)/;
    push @v, "standby=$1 resume=$2 reinit=$3 esd=$4" if $r =~ /standby=(\d+) resume=(\d+) reinit=(\d+) esd=(\S+)/;
    push @v, "touch=$1" if $r =~ /touch-wire: stage=(\d+)/;
    for my $k (qw(dl_stage wdt acks recovery resumes)) { push @v, "$k=$1" if $r =~ /\b$k=(\d+)/; }
    push @v, "light=$1" if $r =~ / on=(\d) sleeps=/; push @v, "pwr=$1" if $r =~ /\bpwr=(\d+)/;
    my $s = join ' ', @v; my $ms = ($now - $t0) * 1000;
    # Awake for long, frames alone are not worth a line.
    my $key = $s; $key =~ s/(frames|val|kick)=\d+ ?//g if $ms > 8000 && !$off;
    printf $f "%7d %s\n", $ms, $s if $key ne $last; $last = $key;
    sleep($ms > 8000 ? 0.2 : 0.03);
}
