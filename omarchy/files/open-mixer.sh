#!/bin/bash
# Brings the openid14 window to the front, or starts it. Matched by its exact
# class: a browser tab about openid14 has the name in its title too.
address=$(hyprctl clients -j | jq -r '[.[] | select(.class == "openid14")][0].address // empty')
if [[ -n $address ]]; then
  hyprctl dispatch "hl.dsp.focus({ window = \"address:$address\" })" >/dev/null 2>&1 ||
    hyprctl dispatch focuswindow "address:$address"
else
  exec setsid uwsm-app -- openid14.desktop
fi
