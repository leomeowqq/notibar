/* notibar config - copy to config.h and recompile */

/*
 * Routing rules. First matching rule wins.
 *   app      - app name (case-insensitive), NULL = any app
 *   urgency  - LOW, NORMAL, CRITICAL or ANY
 *   bar      - 1 = show on the bar, 0 = don't
 *
 * Popups are decided by dunst. Keep dunstrc in sync with these rules:
 * whatever goes to the bar should get "skip_display = true" in dunstrc,
 * otherwise you get both a popup and a bar entry.
 */
static const struct rule rules[] = {
	/* app          urgency    bar */
	/* { "Spotify", ANY,       0 }, */  /* example: ignore an app entirely */
	{ NULL,         CRITICAL,  0 },     /* critical -> dunst popup only */
	{ NULL,         ANY,       1 },     /* everything else -> bar */
};

/* seconds a notification stays on the bar, per urgency; 0 = until replaced or cleared */
static const unsigned int timeouts[] = {
	[LOW]      = 5,
	[NORMAL]   = 10,
	[CRITICAL] = 0,
};

static const int show_app       = 1;   /* prefix text with "app: " */
static const unsigned int maxlen  = 60;  /* max characters of the title on the bar (tooltip is full) */
static const unsigned int maxbody = 240; /* max characters of the message after it, 0 = title only */

/*
 * Clear the bar when the server reports the notification closed.
 * If entries vanish from the bar right after they appear, your dunst
 * version emits NotificationClosed for skip_display notifications - set 0.
 */
static const int clear_on_close = 1;
