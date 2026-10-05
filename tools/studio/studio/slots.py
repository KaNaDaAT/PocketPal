"""Animation slots the firmware asks for. Keep in sync with docs/pack-format.md."""

HOME = ("idle", "happy", "sad", "hungry", "tired", "eat", "sleep", "poked", "petted", "dizzy", "startled")
RUNNER = ("walk", "run", "dash", "jump", "fall", "hurt")
GROUPS = {"home": HOME, "runner": RUNNER}
ALL = HOME + RUNNER

# One hop only. If the target is missing too, idle is used.
BUILTIN_FALLBACK = {"walk": "run", "run": "walk", "dash": "run", "fall": "jump"}

# Inputs a pack can map in "reactions". Long press (menu) and the power button are fixed.
INPUTS = ("tap", "double_tap", "stroke", "swipe_up", "swipe_down", "swipe_left", "swipe_right",
          "button", "button_hold", "shake", "loud_sound")
