# power.sh SECONDS: what the whole tablet uses, from the battery current and the USB input, so it also works on a charger.
# Prints medians and what each part was doing.
sec=${1:-50}
f() { sysctl -n "hw.opd2404_$1" 2>/dev/null; }
D=$(mktemp -d)
echo "screen off: $(f display_sleep) (needs root to change; the power key does it), cores lose power when idle: $(f cpu_idle_deep)"
f display_pacing > $D/p0; f cpu_idle > $D/i0; f wifi_status | grep -o 'cnt=[0-9]*' | head -1 > $D/w0; t0=$(date +%s)
top -l 2 -s $((sec - 6)) -n 14 -o cpu -stats pid,command,cpu,csw > $D/top & 
while [ $(($(date +%s) - t0)) -lt "$sec" ]; do f charger_status | head -1 >> $D/c; f cpufreq_status | grep -oE 'state=[0-9]+|DDR.*lvl=[0-9]+|L3: en=1 vote=[0-9]+|busy=[0-9]+' | tr '\n' ' ' | sed 's/state=//g;s/DDR.*lvl=/ddr=/;s/L3: en=1 vote=/l3=/' >> $D/q; echo >> $D/q; f panel_hz >> $D/h; f backlight_status | grep -o 'cur=[0-9]*' | head -1 >> $D/b; sleep 2; done
wait; f display_pacing > $D/p1; f cpu_idle > $D/i1; f wifi_status | grep -o 'cnt=[0-9]*' | head -1 > $D/w1
awk -v s="$sec" '{for(i=1;i<=NF;i++){split($i,a,"=");v[a[1]]=a[2]} k=v["cycles"]; if(k==old)next; old=k; if(v["valid"]=="")next
  p=v["batt_uv"]/1e6*v["batt_ua"]/1e6; u=v["online"]?v["usb_uv"]/1e6*v["usb_ua"]/1e6:0; n++; P[n]=p+u*.92; B[n]=p; U[n]=u; soc=v["soc"]; T=v["temp"]/100; on=v["online"]}
  function med(X,n, i,j,t,Y){for(i=1;i<=n;i++)Y[i]=X[i];for(i=1;i<=n;i++)for(j=i+1;j<=n;j++)if(Y[j]<Y[i]){t=Y[i];Y[i]=Y[j];Y[j]=t} lo=Y[1];hi=Y[n];return (n%2)?Y[(n+1)/2]:(Y[n/2]+Y[n/2+1])/2}
  END{m=med(P,n); printf "POWER median %.2f W (%.2f-%.2f, %d readings) = battery %.2f + usb %.2f*0.92; charger %d soc %.2f%% battery %.1f C\n",m,lo,hi,n,med(B,n),med(U,n),on,soc/100,T}' $D/c
echo "clocks d0 d1 d2 d3 (median MHz), busy/1000:"; awk '{for(i=1;i<=NF;i++) if($i~/^(ddr|l3|busy)=/){} ; print}' $D/q | awk '{n++; line[n]=$0} END{for(i=1;i<=n;i+=int(n/5)+1)print "  " line[i]}'
echo "panel Hz: $(sort $D/h | uniq -c | tr '\n' ' ') backlight: $(sort $D/b | uniq -c | tr '\n' ' ')"
g() { grep -oE "$2=[0-9]+" $D/$1 | head -1 | cut -d= -f2; }
echo "frames/s: $(( ($(g p1 latches) - $(g p0 latches)) / sec )) wifi irq/s: $(( ($(cut -d= -f2 $D/w1) - $(cut -d= -f2 $D/w0)) / sec ))"
for c in 0 1 2 3 4 5 6 7; do a=$(grep "cpu$c:" $D/i0 | grep -oE 'res_ms=[0-9]+' | cut -d= -f2); b=$(grep "cpu$c:" $D/i1 | grep -oE 'res_ms=[0-9]+' | cut -d= -f2); printf 'cpu%d off %d%%  ' $c $(( (b - a) / 10 / (sec) )); done; echo
grep -E 'd4\(|err=' $D/i1 | head -1
awk '/^Processes/{r++} r==2' $D/top | grep -vE '^(Shared|MemRegions|PhysMem|VM|Networks|Disks|$)' | head -20
f thermal_status | head -1 | cut -c1-140
rm -rf $D
