# battery-percent
Source: https://github.com/AlixANNERAUD/battery-percent
Copyright (c) 2021 Alix ANNERAUD; MIT (LICENSE).
Source snapshot inspected from the public main branch on 2026-12-08.
https://raw.githubusercontent.com/AlixANNERAUD/battery-percent/main/src/battery_percent.c
https://raw.githubusercontent.com/AlixANNERAUD/battery-percent/main/include/battery_percent.h

The C implementation and curve values are transcribed from the inspected
upstream source, with formatting normalized. The public header declarations
are retained and documentation comments condensed. A full commit identifier
could not be retrieved; this is a locally frozen snapshot, not a claim of
byte-identical checkout of a tagged release. No network download at build time.

Corne V7 policy lives in ../battery_reporting.c. The library's original
LiPo curve, EMA and direction-selecting stabilizer are retained unchanged.
Inspired by documented voltage-only concepts in
https://github.com/daimonkor/esphome-li-battery (README and core), this is an
independent C integration, not a copy of ESPHome code. A confirmation filter (median of last accepted voltage and two consecutive
raw readings) guards the existing EMA, and confirmed recovery can raise the
estimate. A confirmed 100 mV change re-primes the EMA; critical entry is
not delayed by its hysteresis. The 3450 mV immediate warning is retained.
A 20-minute, voltage-bounded full hold (start >=4177 mV on battery power,
continue only while the median is >=4140 mV) is a conservative local policy,
not a claim of detected charge completion. USB presence is not proof of
charging. Ordinary idle retains RAM history; USB transitions re-prime it;
System OFF resets it on reboot. No persistence in flash, new measurements,
timers or additional BLE service is introduced. The thresholds are generic
LiPo defaults, not calibration data for the individual cells.

## Local source SHA-256

- `battery_percent.c`: `710207150ccab6bb2a98bbb0839be8ac150e217795b303d2f251048750711ec3`
- `battery_percent.h`: `8b70eb358c0c276f81522ee9b8192c0050a6b878a2e091e1896ef77908b1008f`
- `LICENSE`: `d1148247e03ca7a77df72d006086624c20d3ed68f46d170d7dc4d4cd68860437`
