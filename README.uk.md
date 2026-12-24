# notibar

notibar - сповіщення в Waybar поруч із dunst. Написано на чистому C.

dunst лишається сервером сповіщень (попапи, історія), а notibar пасивно
слухає D-Bus як монітор, бачить кожен виклик `Notify`, розподіляє за
правилами з `config.h` і друкує JSON-рядок для custom-модуля Waybar.

Залежність одна: sd-bus (`libsystemd`, або `basu` на системах без systemd).

[English](README.md)

## Збірка

```sh
make                 # створить config.h з config.def.h
sudo make install
# без systemd (Void, Alpine):
make SDBUS=basu
```

Після правок у `config.h` - `make && sudo make install`, потім перезапустити Waybar.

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

Текст: `програма: заголовок: повідомлення`. Довжини заголовка і повідомлення -
`maxlen` і `maxbody` у `config.h`.

Коли час сповіщення вийшов, приходить порожній текст з класом `expired`, а коли
його прибрали (ПКМ, dunst) - з класом `empty`. Так скрипт-обгортка, що прокручує довгий
текст, може спершу докрутити його до кінця.

- ЛКМ - показати останнє сповіщення попапом dunst.
- ПКМ - прибрати з бару.

`style.css`:

```css
#custom-notif          { padding: 0 8px; }
#custom-notif.low      { opacity: 0.7; }
#custom-notif.critical { color: @color1; }
```

## dunst

Те, що йде в бар, у dunst треба сховати, інакше буде і попап, і бар.
Для правил за замовчуванням (low і normal у бар, critical попапом) у `dunstrc`:

```ini
[to_bar_low]
    msg_urgency = low
    skip_display = true

[to_bar_normal]
    msg_urgency = normal
    skip_display = true
```

`skip_display` не показує попап, але зберігає сповіщення в історії,
тому `dunstctl history-pop` по кліку на бар працює.

Якщо міняєш правила в `config.h`, онови й `dunstrc`, щоб вони збігались.

## Якщо щось не так

- Сповіщення зникає з бару одразу після появи: твоя версія dunst надсилає
  `NotificationClosed` для `skip_display`. Постав `clear_on_close = 0` у `config.h`.
- Модуль порожній: запусти `notibar` у терміналі й надішли `notify-send test`.
  Має з'явитись JSON-рядок.
