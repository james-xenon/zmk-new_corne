# SPDX-License-Identifier: MIT
target_sources(app PRIVATE src/behavior_auto_repeat.c)
# Official Nordic errata workaround: both nRF52840 halves, silicon-gated.
if((CONFIG_SHIELD_EYELASH_CORNE_LEFT OR CONFIG_SHIELD_EYELASH_CORNE_RIGHT) AND
   CONFIG_SOC_NRF52840 AND CONFIG_ZMK_SPLIT)
  target_sources(app PRIVATE src/power_errata.c)
endif()
