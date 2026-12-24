/*
 * notibar - show freedesktop notifications in waybar, leave popups to dunst.
 *
 * It does NOT own org.freedesktop.Notifications. It becomes a passive D-Bus
 * monitor, sees every Notify call that goes to dunst, routes it by the rules
 * in config.h and prints one JSON line per change for a waybar custom module.
 *
 * SIGUSR1 clears the bar.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#ifdef USE_BASU
#include <basu/sd-bus.h>
#else
#include <systemd/sd-bus.h>
#endif

enum { LOW, NORMAL, CRITICAL, ANY };

struct rule {
	const char *app;
	int urgency;
	int bar;
};

#include "config.h"

#define IFACE "org.freedesktop.Notifications"
#define LEN(a) (sizeof(a) / sizeof((a)[0]))

static const char *urgname[] = { "low", "normal", "critical" };

static struct {
	int active;
	uint32_t id;          /* server-assigned id, 0 until the reply is seen */
	uint64_t cookie;      /* serial of the Notify call, to match the reply */
	char sender[256];
	char app[128];
	char summary[512];
	char body[2048];
	int urgency;
	uint64_t expires;     /* CLOCK_MONOTONIC usec, 0 = never */
} cur;

static volatile sig_atomic_t want_clear;

static void
die(const char *msg, int err)
{
	fprintf(stderr, "notibar: %s: %s\n", msg, strerror(err < 0 ? -err : err));
	exit(1);
}

static uint64_t
now_usec(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (uint64_t)ts.tv_sec * 1000000ULL + ts.tv_nsec / 1000;
}

static void
copy(char *dst, size_t n, const char *src)
{
	snprintf(dst, n, "%s", src ? src : "");
}

/* Body may contain simple markup: drop tags, decode the basic entities. */
static void
strip_markup(char *s)
{
	static const struct { const char *ent; char c; } ents[] = {
		{ "&amp;", '&' }, { "&lt;", '<' }, { "&gt;", '>' },
		{ "&quot;", '"' }, { "&apos;", '\'' },
	};
	char *r = s, *w = s;
	size_t i;

	while (*r) {
		if (*r == '<') {
			char *end = strchr(r, '>');
			if (end) {
				r = end + 1;
				continue;
			}
		}
		if (*r == '&') {
			for (i = 0; i < LEN(ents); i++) {
				size_t l = strlen(ents[i].ent);
				if (!strncmp(r, ents[i].ent, l)) {
					*w++ = ents[i].c;
					r += l;
					break;
				}
			}
			if (i < LEN(ents))
				continue;
		}
		*w++ = *r++;
	}
	*w = '\0';
}

/*
 * Write s escaped for both JSON and Pango markup (waybar treats text as markup).
 * maxchars counts UTF-8 code points, 0 = unlimited. With keep_nl newlines
 * survive as \n, otherwise all whitespace collapses to single spaces.
 */
static void
put(const char *s, unsigned int maxchars, int keep_nl)
{
	unsigned int n = 0;
	int space = 0;
	unsigned char c;

	for (; (c = (unsigned char)*s); s++) {
		if ((c & 0xC0) != 0x80) {          /* start of a code point */
			if (maxchars && n == maxchars) {
				fputs("\xe2\x80\xa6", stdout); /* ellipsis */
				return;
			}
			n++;
		}
		if (c == '\n' && keep_nl) {
			fputs("\\n", stdout);
			space = 0;
			continue;
		}
		if (c < 0x20 || c == ' ') {
			if (!space)
				putchar(' ');
			space = 1;
			continue;
		}
		space = 0;
		switch (c) {
		case '"':  fputs("\\\"", stdout); break;
		case '\\': fputs("\\\\", stdout); break;
		case '&':  fputs("&amp;", stdout); break;
		case '<':  fputs("&lt;", stdout); break;
		case '>':  fputs("&gt;", stdout); break;
		default:   putchar(c);
		}
	}
}

static void
print_state(void)
{
	if (!cur.active) {
		puts("{\"text\":\"\",\"tooltip\":\"\",\"class\":\"empty\"}");
		fflush(stdout);
		return;
	}

	fputs("{\"text\":\"", stdout);
	if (show_app && *cur.app) {
		put(cur.app, 24, 0);
		fputs(": ", stdout);
	}
	if (*cur.summary)
		put(cur.summary, maxlen, 0);
	if (*cur.summary && *cur.body && maxbody)
		fputs(": ", stdout);
	if (*cur.body && (maxbody || !*cur.summary))
		put(cur.body, maxbody ? maxbody : maxlen, 0);

	fputs("\",\"tooltip\":\"", stdout);
	put(cur.summary, 0, 1);
	if (*cur.summary && *cur.body)
		fputs("\\n", stdout);
	put(cur.body, 0, 1);

	printf("\",\"class\":\"%s\",\"alt\":\"%s\"}\n",
	       urgname[cur.urgency], urgname[cur.urgency]);
	fflush(stdout);
}

static void
clear(void)
{
	memset(&cur, 0, sizeof(cur));
	print_state();
}

/* Time is up. Empty text like clear(), but another class: a script that scrolls
 * the text can finish the message first. */
static void
expire(void)
{
	memset(&cur, 0, sizeof(cur));
	puts("{\"text\":\"\",\"tooltip\":\"\",\"class\":\"expired\"}");
	fflush(stdout);
}

static int
route(const char *app, int urgency)
{
	size_t i;

	for (i = 0; i < LEN(rules); i++) {
		const struct rule *r = &rules[i];
		if (r->app && strcasecmp(r->app, app))
			continue;
		if (r->urgency != ANY && r->urgency != urgency)
			continue;
		return r->bar;
	}
	return 0;
}

/* Notify(s app, u replaces_id, s icon, s summary, s body, as actions, a{sv} hints, i timeout) */
static void
on_notify(sd_bus_message *m)
{
	const char *app, *icon, *summary, *body, *key, *contents;
	uint32_t replaces;
	uint64_t cookie = 0;
	uint8_t u;
	char type;
	int urgency = NORMAL, r;

	if (sd_bus_message_read(m, "susss", &app, &replaces, &icon, &summary, &body) < 0)
		return;
	if (sd_bus_message_skip(m, "as") < 0)
		return;
	if (sd_bus_message_enter_container(m, 'a', "{sv}") < 0)
		return;
	while ((r = sd_bus_message_enter_container(m, 'e', "sv")) > 0) {
		if (sd_bus_message_read(m, "s", &key) < 0)
			return;
		if (!strcmp(key, "urgency")
		    && sd_bus_message_peek_type(m, &type, &contents) >= 0
		    && contents && !strcmp(contents, "y")) {
			if (sd_bus_message_read(m, "v", "y", &u) < 0)
				return;
			urgency = u <= CRITICAL ? u : NORMAL;
		} else if (sd_bus_message_skip(m, "v") < 0) {
			return;
		}
		if (sd_bus_message_exit_container(m) < 0)
			return;
	}

	if (!route(app, urgency)) {
		/* a bar entry got replaced by something that doesn't belong there */
		if (cur.active && replaces && replaces == cur.id)
			clear();
		return;
	}

	sd_bus_message_get_cookie(m, &cookie);
	memset(&cur, 0, sizeof(cur));
	cur.active = 1;
	cur.id = replaces;
	cur.cookie = cookie;
	copy(cur.sender, sizeof(cur.sender), sd_bus_message_get_sender(m));
	copy(cur.app, sizeof(cur.app), app);
	copy(cur.summary, sizeof(cur.summary), summary);
	copy(cur.body, sizeof(cur.body), body);
	strip_markup(cur.body);
	cur.urgency = urgency;
	if (timeouts[urgency])
		cur.expires = now_usec() + (uint64_t)timeouts[urgency] * 1000000ULL;
	print_state();
}

/* The reply to Notify carries the id the server assigned. */
static void
on_return(sd_bus_message *m)
{
	const char *dest;
	uint64_t reply = 0;
	uint32_t id;

	if (!cur.active || !cur.cookie)
		return;
	if (sd_bus_message_get_reply_cookie(m, &reply) < 0 || reply != cur.cookie)
		return;
	dest = sd_bus_message_get_destination(m);
	if (!dest || strcmp(dest, cur.sender))
		return;
	if (!sd_bus_message_has_signature(m, "u"))
		return;
	if (sd_bus_message_read(m, "u", &id) > 0)
		cur.id = id;
	cur.cookie = 0;
}

static void
on_closed(sd_bus_message *m)
{
	uint32_t id;

	if (sd_bus_message_read(m, "u", &id) < 0)
		return;
	if (cur.active && cur.id && id == cur.id)
		clear();
}

static void
dispatch(sd_bus_message *m)
{
	uint8_t type;

	if (sd_bus_message_get_type(m, &type) < 0)
		return;
	if (type == SD_BUS_MESSAGE_METHOD_CALL) {
		if (sd_bus_message_is_method_call(m, IFACE, "Notify"))
			on_notify(m);
		else if (clear_on_close && sd_bus_message_is_method_call(m, IFACE, "CloseNotification"))
			on_closed(m);
	} else if (type == SD_BUS_MESSAGE_METHOD_RETURN) {
		on_return(m);
	} else if (type == SD_BUS_MESSAGE_SIGNAL) {
		if (clear_on_close && sd_bus_message_is_signal(m, IFACE, "NotificationClosed"))
			on_closed(m);
	}
}

static void
on_usr1(int sig)
{
	(void)sig;
	want_clear = 1;
}

static sd_bus *
open_monitor(void)
{
	static const char *matches[] = {
		"type='method_call',interface='" IFACE "',member='Notify'",
		"type='method_call',interface='" IFACE "',member='CloseNotification'",
		"type='signal',interface='" IFACE "',member='NotificationClosed'",
		"type='method_return'",
		NULL
	};
	sd_bus_error err = SD_BUS_ERROR_NULL;
	sd_bus_message *call = NULL;
	sd_bus *bus = NULL;
	const char *addr, *rt;
	char buf[512];
	int r;

	if (!(addr = getenv("DBUS_SESSION_BUS_ADDRESS"))) {
		if (!(rt = getenv("XDG_RUNTIME_DIR")))
			die("no DBUS_SESSION_BUS_ADDRESS or XDG_RUNTIME_DIR", EINVAL);
		snprintf(buf, sizeof(buf), "unix:path=%s/bus", rt);
		addr = buf;
	}

	if ((r = sd_bus_new(&bus)) < 0)
		die("sd_bus_new", r);
	/* monitors must never send anything, or the bus drops them */
	if ((r = sd_bus_set_monitor(bus, 1)) < 0)
		die("sd_bus_set_monitor", r);
	if ((r = sd_bus_set_address(bus, addr)) < 0)
		die("sd_bus_set_address", r);
	if ((r = sd_bus_set_bus_client(bus, 1)) < 0)
		die("sd_bus_set_bus_client", r);
	if ((r = sd_bus_start(bus)) < 0)
		die("connecting to session bus", r);

	if ((r = sd_bus_message_new_method_call(bus, &call, "org.freedesktop.DBus",
	        "/org/freedesktop/DBus", "org.freedesktop.DBus.Monitoring",
	        "BecomeMonitor")) < 0)
		die("BecomeMonitor message", r);
	if ((r = sd_bus_message_append_strv(call, (char **)matches)) < 0
	    || (r = sd_bus_message_append(call, "u", 0)) < 0)
		die("BecomeMonitor args", r);
	if ((r = sd_bus_call(bus, call, 0, &err, NULL)) < 0) {
		fprintf(stderr, "notibar: BecomeMonitor: %s\n", err.message ? err.message : strerror(-r));
		exit(1);
	}
	sd_bus_message_unref(call);
	sd_bus_error_free(&err);
	return bus;
}

int
main(void)
{
	struct sigaction sa = { 0 };
	sd_bus_message *m;
	sd_bus *bus;
	uint64_t now, wait;
	int r;

	sa.sa_handler = on_usr1;       /* no SA_RESTART: we want sd_bus_wait to wake */
	sigemptyset(&sa.sa_mask);
	sigaction(SIGUSR1, &sa, NULL);

	bus = open_monitor();
	print_state();

	for (;;) {
		if (want_clear) {
			want_clear = 0;
			clear();
		}
		if (cur.active && cur.expires && now_usec() >= cur.expires)
			expire();

		m = NULL;
		r = sd_bus_process(bus, &m);
		if (r < 0) {
			if (r == -EINTR)
				continue;
			die("sd_bus_process", r);
		}
		if (m) {
			dispatch(m);
			sd_bus_message_unref(m);
			continue;
		}
		if (r > 0)
			continue;

		wait = UINT64_MAX;
		if (cur.active && cur.expires) {
			now = now_usec();
			wait = cur.expires > now ? cur.expires - now : 0;
		}
		r = sd_bus_wait(bus, wait);
		if (r < 0 && r != -EINTR)
			die("sd_bus_wait", r);
	}
}
