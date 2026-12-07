#!/bin/sh
# Install an extra for this user (~/.local/bin, ~/.config/autostart) and (re)start it.
#   scripts/install-user.sh hue
set -eu
cd "$(dirname "$0")/.."

case "${1:-}" in
phone)
	program=zacos9-extra-phone
	desktop=phone/data/zacos9-extra-phone.desktop
	built=build/phone/$program
	;;
hue)
	program=zacos9-collar-hue
	desktop=hue/data/zacos9-collar-hue.desktop
	built=build/hue/$program
	;;
turntable)
	program=zacos9-collar-turntable
	desktop=turntable/data/zacos9-collar-turntable.desktop
	built=build/turntable/$program
	;;
gameplayer)
	program=zacos9-gameplayer
	desktop=gameplayer/data/zacos9-gameplayer.desktop
	built=build/gameplayer/$program
	scripts/build.sh >/dev/null
	bin="$HOME/.local/bin"
	install -Dm755 "$built" "$bin/$program"
	mkdir -p "$HOME/.local/share/applications"
	install -Dm644 "$desktop" "$HOME/.local/share/applications/$(basename "$desktop")"
	echo "Installed $program to $bin and its desktop entry to ~/.local/share/applications."
	echo "Double-click a game file to play it, or run: $bin/$program --play <game>"
	exit 0
	;;
zaccard)
	scripts/build.sh >/dev/null
	bin="$HOME/.local/bin"
	apps="$HOME/.local/share/applications"
	icons="$HOME/.local/share/icons/hicolor"
	install -Dm755 build/zaccard/zacos9-zaccard "$bin/zacos9-zaccard"
	install -Dm644 zaccard/data/zaccard.desktop "$apps/zaccard.desktop"
	install -Dm644 zaccard/data/zacos9-zaccard-16.png "$icons/16x16/apps/zacos9-zaccard.png"
	install -Dm644 zaccard/data/zacos9-zaccard-32.png "$icons/32x32/apps/zacos9-zaccard.png"
	echo "Installed ZacCard to $bin; open it from Applications."
	exit 0
	;;
organizer)
	scripts/build.sh organizer/zacos9-organizer >/dev/null
	bin="$HOME/.local/bin"
	apps="$HOME/.local/share/applications"
	icons="$HOME/.local/share/icons/hicolor"
	install -Dm755 build/organizer/zacos9-organizer "$bin/zacos9-organizer"
	install -Dm644 organizer/data/zacorganizer.desktop "$apps/zacorganizer.desktop"
	if [ -f organizer/data/google-client.json ]; then
		install -Dm644 organizer/data/google-client.json "$HOME/.local/share/zacos9/google-client.json"
	else
		echo "No organizer/data/google-client.json; Google sign-in will ask for your own OAuth client."
	fi
	for size in 16 32 64; do
		install -Dm644 "organizer/data/zacos9-organizer-$size.png" \
			"$icons/${size}x${size}/apps/zacos9-organizer.png"
	done
	echo "Installed zacOrganizer to $bin; open it from Applications."
	echo "Install the Phone extra too, for the phone calendar import."
	exit 0
	;;
frontdesk)
	scripts/build.sh >/dev/null
	bin="$HOME/.local/bin"
	apps="$HOME/.local/share/applications"
	install -Dm755 build/frontdesk/zacos9-frontdesk "$bin/zacos9-frontdesk"
	install -Dm755 build/frontdesk/zacos9-frontdesk-setup "$bin/zacos9-frontdesk-setup"
	mkdir -p "$apps"
	install -Dm644 frontdesk/data/zacos9-frontdesk.desktop "$apps/zacos9-frontdesk.desktop"
	install -Dm644 frontdesk/data/zacos9-frontdesk-setup.desktop "$apps/zacos9-frontdesk-setup.desktop"
	echo "Installed Front Desk and Front Desk Setup to $bin."
	echo "Run Front Desk Setup to choose a person, then log out and back in."
	exit 0
	;;
*)
	echo "usage: $0 phone|hue|turntable|gameplayer|frontdesk|zaccard|organizer" >&2
	exit 2
	;;
esac

scripts/build.sh >/dev/null
bin="$HOME/.local/bin"
autostart="${XDG_CONFIG_HOME:-$HOME/.config}/autostart"
install -Dm755 "$built" "$bin/$program"
mkdir -p "$autostart"
# Autostart runs with a minimal PATH, so name the program by its full path.
sed "s|^Exec=.*|Exec=$bin/$program|" "$desktop" >"$autostart/$(basename "$desktop")"

pkill -x -f "$bin/$program" 2>/dev/null || true
setsid -f "$bin/$program" >/dev/null 2>&1 </dev/null
echo "Installed $program to $bin and started it; it starts at every login."
