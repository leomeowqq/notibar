# notibar

notibar - notifications in [Waybar](https://github.com/Alexays/Waybar), next to [dunst](https://dunst-project.org). Written in pure C.

dunst stays the notification server (popups, history). notibar attaches to the
session bus as a passive monitor, sees every `Notify` call, routes it by the
rules in `config.h` and prints one JSON line per change for a Waybar custom
module. It never owns `org.freedesktop.Notifications`, so it doesn't fight dunst.

One dependency: sd-bus (`libsystemd`, or `basu` on systems without systemd).
Configured suckless-style: edit `config.h`, recompile.

[Українською](README.uk.md)

## Build

```sh
make                 # creates config.h from config.def.h
sudo make install
# without systemd (Void, Alpine):
make SDBUS=basu
```

After editing `config.h`: `make && sudo make install`, then restart Waybar.

## Routing

```c
static const struct rule rules[] = {
	/* app          urgency    bar */
	{ NULL,         CRITICAL,  0 },     /* critical -> dunst popup only */
	{ NULL,         ANY,       1 },     /* everything else -> bar */
};
```

First matching rule wins. Each urgency level has its own on-bar timeout.

## Waybar

`config.jsonc`:

```jsonc
"custom/notif": {
    "exec": "notibar",
    "return-type": "json",
    "max-length": 80,
    "on-click": "dunstctl history-pop",
    "on-click-right": "pkill -USR1 -x notibar"
}
```

The text is `app: summary: body`. The summary and body lengths are `maxlen`
and `maxbody` in `config.h`.

When a notification times out, an empty text comes with the class `expired`;
when it is cleared (right click, dunst) - with the class `empty`. So a wrapper
script that scrolls long text can finish it first.

- Left click - show the latest notification as a dunst popup.
- Right click - clear the bar (`SIGUSR1`).

`style.css`:

```css
#custom-notif          { padding: 0 8px; }
#custom-notif.low      { opacity: 0.7; }
#custom-notif.critical { color: @color1; }
```

The module gets the classes `low`, `normal`, `critical`, `empty` and `expired`.

## dunst

Whatever goes to the bar should be hidden in dunst, or you get both a popup and
a bar entry. For the default rules (low and normal to the bar, critical as a
popup), add to `dunstrc`:

```ini
[to_bar_low]
    msg_urgency = low
    skip_display = true

[to_bar_normal]
    msg_urgency = normal
    skip_display = true
```

`skip_display` suppresses the popup but keeps the notification in history, so
`dunstctl history-pop` on click still works. Keep `dunstrc` in sync with
`config.h` when you change the rules.

## Troubleshooting

- **Entries vanish from the bar right after they appear** - your dunst version
  emits `NotificationClosed` for `skip_display` notifications. Set
  `clear_on_close = 0` in `config.h`.
- **Module stays empty** - run `notibar` in a terminal and send
  `notify-send test`. A JSON line should appear.

## License

MIT
