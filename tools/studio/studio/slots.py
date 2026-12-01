"""Animation slots the firmware asks for. Keep in sync with docs/pack-format.md."""

HOME = ("idle", "happy", "sad", "hungry", "tired", "eat", "sleep", "poked", "petted", "dizzy", "startled",
        "stroll", "scamper")
RUNNER = ("walk", "run", "dash", "jump", "fall", "hurt")
GROUPS = {"home": HOME, "runner": RUNNER}
ALL = HOME + RUNNER

# One hop only. If the target is missing too, idle is used.
BUILTIN_FALLBACK = {"walk": "run", "run": "walk", "dash": "run", "fall": "jump", "scamper": "stroll"}

# Sound triggers the games and menus fire, besides animation and event names. Triggers that start
# with "music" loop: music plays at home (while the pet is awake) and music_game in the games.
SOUND_TRIGGERS = ("coin", "crate", "spring", "game_over", "menu", "music", "music_game")

# Inputs a pack can map in "reactions". The BOOT button (menu) and the PWR button are fixed.
INPUTS = ("tap", "double_tap", "stroke", "swipe_up", "swipe_down", "swipe_left", "swipe_right",
          "button_hold", "shake", "loud_sound")
