# SPDX-License-Identifier: MIT
target_sources(app PRIVATE src/behavior_auto_repeat.c)
# Official Nordic errata workaround: right peripheral only.
if(CONFIG_SHIELD_EYELASH_CORNE_RIGHT AND CONFIG_SOC_NRF52840 AND
   CONFIG_ZMK_SPLIT AND NOT CONFIG_ZMK_SPLIT_ROLE_CENTRAL)
  target_sources(app PRIVATE src/power_errata.c)
endif()
