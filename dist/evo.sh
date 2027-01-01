#!/bin/sh
# evo.sh: evo instead of neutrino. Started by /etc/init.d/start-app (inittab
# "app") when /var/etc/.start-app says "evo", or always in an image with evo
# alone; stays in the foreground and keeps evod (the backend) and evo-browser
# (the interface) running, each started again when it ends.
# Images from before start-app have it as /etc/init.d/start_evo, too: there
# start_neutrino runs it when /var/etc/.evo exists.
#
# Exit actions as neutrino's: a line in /tmp/evo.exit-action —
#   poweroff | reboot | restart (evod and the browser anew) |
#   neutrino (back to neutrino: the setting above is removed)
#
# /var/tuxbox/evo/start.conf (optional, sourced) may set
#   EVOD_ARGS            extra evod options (default: none: the interface on
#                        port 8090, off the box only with the token of
#                        api.secret.json, the web interface on port 80;
#                        --listen 127.0.0.1 keeps 8090 to the box itself)
#   EVO_BROWSER_ARGS     evo-browser options (default: none)
#   EVO_LOG_MAX_KB       size limit of evod's and evo-browser's logs in /tmp
#                        (RAM) in KiB (default: 1024); a log over it keeps its
#                        newer half
#   EVO_DEBUG            non-empty: evod logs its debug messages too

. /etc/init.d/globals
. /etc/init.d/functions

START_APP=/var/etc/.start-app
START_APP_AGAIN=/tmp/.start-app
EVO_FLAG=/var/etc/.evo
EVO_CONFIG=/var/tuxbox/evo
ACTION_FILE=/tmp/evo.exit-action
LOG=/tmp/evod.log
BROWSER_LOG=/tmp/evo-browser.log

EVOD_ARGS=""
EVO_BROWSER_ARGS=""
EVO_LOG_MAX_KB=1024
EVO_DEBUG=""
[ -r $EVO_CONFIG/start.conf ] && . $EVO_CONFIG/start.conf

mkdir -p $EVO_CONFIG

start_evod() {
	LOGINFO "starting evod"
	# evod's system module writes exit actions only when this script runs it
	EVO_SUPERVISED=1 EVO_DEBUG=$EVO_DEBUG evod --config $EVO_CONFIG $EVOD_ARGS >> $LOG 2>&1 &
}

start_browser() {
	LOGINFO "starting evo-browser $EVO_BROWSER_ARGS"
	# appended (O_APPEND), so cap_log can cut it while the browser writes
	evo-browser $EVO_BROWSER_ARGS >> $BROWSER_LOG 2>&1 &
}

# a log over EVO_LOG_MAX_KB keeps its newer half, from the first whole
# line on; cut in place: evod and the browser write with O_APPEND and go on
# at the new end (lines written while it is cut are lost)
cap_log() {
	size=$(stat -c %s "$1" 2> /dev/null) || return
	[ "$size" -gt $((EVO_LOG_MAX_KB * 1024)) ] || return
	tail -c $((EVO_LOG_MAX_KB * 512)) "$1" | sed 1d > "$1.cut" &&
		cat "$1.cut" > "$1"
	rm -f "$1.cut"
}

# evod ends its modules on SIGTERM (unicable: the user band is freed,
# the EPG cache written): a few seconds
# The browser's WPE processes (WPEWebProcess draws through the box's
# graphics driver) go with it: whoever takes the display next (neutrino)
# must not start while they still hold it.
stop_all() {
	killall evo-browser WPEWebProcess WPENetworkProcess 2> /dev/null
	killall evod 2> /dev/null
	i=0
	while pidof evod evo-browser WPEWebProcess WPENetworkProcess > /dev/null && [ $i -lt 15 ]; do
		sleep 1
		i=$((i + 1))
	done
	killall -9 evod evo-browser WPEWebProcess WPENetworkProcess 2> /dev/null
	sleep 1
}

# neutrino may still be about to quit; it has to release the tuners first
wait_for_neutrino() {
	i=0
	while pidof neutrino > /dev/null; do
		if [ $i -ge 20 ]; then
			LOGWARN "neutrino did not quit in time, killing it"
			killall -9 neutrino 2> /dev/null
			sleep 1
			break
		fi
		sleep 1
		i=$((i + 1))
	done
}

wait_for_neutrino

# the log of the last run stays for a look, the one before is dropped
[ -e $LOG ] && mv -f $LOG $LOG.old
rm -f $BROWSER_LOG
rm -f $ACTION_FILE
display_msg "evo"

while true; do
	if [ -r $ACTION_FILE ]; then
		read -r ACTION < $ACTION_FILE
		rm -f $ACTION_FILE
		LOGINFO "evo's exit action is \"$ACTION\""
		case "$ACTION" in
			poweroff)
				stop_all
				display_msg "evo: POWEROFF"
				poweroff
				exit 0
			;;
			reboot)
				stop_all
				display_msg "evo: REBOOT"
				reboot
				exit 0
			;;
			restart)
				stop_all
			;;
			neutrino)
				# an image with evo alone has none
				if [ -x /usr/bin/neutrino.sh ]; then
					stop_all
					# start-app reads the setting again once this ends
					: > $START_APP_AGAIN
					rm -f $START_APP $EVO_FLAG
					exit 0
				elif [ -x /etc/init.d/start_neutrino ]; then
					stop_all
					rm -f $EVO_FLAG
					exec /etc/init.d/start_neutrino
				fi
			;;
		esac
	fi

	pidof evod > /dev/null || start_evod
	# the browser waits for evod by itself (showing the eVo splash)
	if [ -x /usr/bin/evo-browser ] && ! pidof evo-browser > /dev/null; then
		start_browser
	fi
	cap_log $LOG
	cap_log $BROWSER_LOG
	sleep 2
done
