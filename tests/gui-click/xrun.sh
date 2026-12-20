#!/bin/bash
# Spustí příkaz (scénáře harnessu) pod virtuálním X serverem Xvfb se správcem oken openbox.
#
# Vstup z input_x11.py jde do virtuální plochy, takže nebere myš ani klávesnici uživatele.
#   tests/gui-click/xrun.sh python3 tests/gui-click/scen_save.py
#
# Proměnné:
#   CLICK_SCREEN  rozměr plochy (výchozí 5760x2160)
#   CLICK_SCALE   měřítko UI pro --ui-dpi-scale (výchozí 1.75, čte ho clickapp.py)
#   CLICK_XROOT   kořen s rozbalenými balíky xvfb, x11-xkb-utils a openbox, když nejsou nainstalované
#
# Potřebuje Xvfb, openbox, setxkbmap, python3 s Pillow (XCB) a libXtst.
set -u

screen="${CLICK_SCREEN:-5760x2160}"
tmp="$(mktemp -d)"
export HOME="$tmp" XDG_CONFIG_HOME="$tmp/config" XDG_RUNTIME_DIR="$tmp/run"
mkdir -p "$XDG_CONFIG_HOME/openbox" "$XDG_RUNTIME_DIR"
chmod 700 "$XDG_RUNTIME_DIR"
unset WAYLAND_DISPLAY XAUTHORITY
# Vstupní metoda z plochy uživatele (GNOME: XMODIFIERS=@im=ibus) na Xvfb neběží. SDL pak nemá XIC a text z XLookupString,
# který je v UTF-8 (aplikace volá setlocale), převede ještě jednou jako Latin-1: "Ž" se zapíše jako "Å½".
# Bez proměnné text přijde správně (ověřeno 2026-12-18 se SDL 3.4.2 během scen_dialog.py V1_bookmarks a V2_utf8;
# že Xlib pak otevře vlastní vstupní metodu, je hypotéza).
unset XMODIFIERS

if [ -n "${CLICK_XROOT:-}" ]; then
    export PATH="$CLICK_XROOT/usr/bin:$PATH"
    export XDG_DATA_DIRS="$CLICK_XROOT/usr/share:/usr/local/share:/usr/share"
    xlib="$CLICK_XROOT/usr/lib/$(uname -m)-linux-gnu"
else
    xlib=""
fi

# Bez klávesových zkratek správce oken (Alt+šipky a podobné patří aplikaci); klik okno aktivuje a vynese,
# i s drženým Ctrl nebo Shift (Ctrl+tah, výběr řádků), jako běžná prostředí.
cat > "$XDG_CONFIG_HOME/openbox/rc.xml" <<'XML'
<?xml version="1.0" encoding="UTF-8"?>
<openbox_config xmlns="http://openbox.org/3.4/rc">
  <focus><focusNew>yes</focusNew><followMouse>no</followMouse><raiseOnFocus>no</raiseOnFocus></focus>
  <placement><policy>Smart</policy><center>no</center></placement>
  <desktops><number>1</number></desktops>
  <keyboard/>
  <mouse>
    <dragThreshold>1</dragThreshold>
    <context name="Titlebar">
      <mousebind button="Left" action="Press"><action name="Focus"/><action name="Raise"/></mousebind>
      <mousebind button="Left" action="Drag"><action name="Move"/></mousebind>
    </context>
    <context name="Client">
      <mousebind button="Left" action="Press"><action name="Focus"/><action name="Raise"/></mousebind>
      <mousebind button="C-Left" action="Press"><action name="Focus"/><action name="Raise"/></mousebind>
      <mousebind button="S-Left" action="Press"><action name="Focus"/><action name="Raise"/></mousebind>
      <mousebind button="Right" action="Press"><action name="Focus"/><action name="Raise"/></mousebind>
    </context>
    <context name="Close"><mousebind button="Left" action="Click"><action name="Close"/></mousebind></context>
  </mouse>
</openbox_config>
XML

# Otevření odkazu nebo složky (SDL_OpenURL volá xdg-open) se jen zapíše, nic se nespustí; čte ho clickapp.opened_urls().
mkdir -p "$tmp/bin"
cat > "$tmp/bin/xdg-open" <<'SH'
#!/bin/sh
printf '%s\n' "$1" >> "$CLICK_URL_LOG"
SH
chmod +x "$tmp/bin/xdg-open"
# Systémové chybové okno kreslí SDL programem zenity: náhrada text zapíše (čte ho clickapp.App.system_box()) a potvrdí OK.
cat > "$tmp/bin/zenity" <<'SH'
#!/bin/sh
[ "$1" = --version ] && { echo 4.0.1; exit 0; }
while [ $# -gt 0 ]; do [ "$1" = --text ] && printf '%s\000' "$2" >> "$CLICK_BOX_LOG"; shift; done
echo OK
SH
chmod +x "$tmp/bin/zenity"
export CLICK_BOX_LOG="$tmp/boxes.log"
: > "$CLICK_BOX_LOG"
export PATH="$tmp/bin:$PATH" CLICK_URL_LOG="$tmp/urls.log"
: > "$CLICK_URL_LOG"

pids=()
cleanup() {
    for p in "${pids[@]}"; do kill "$p" 2>/dev/null; done
    wait 2>/dev/null
    rm -rf "$tmp"
}
trap cleanup EXIT

LD_LIBRARY_PATH="$xlib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" \
    Xvfb -displayfd 3 -screen 0 "${screen}x24" -nolisten tcp -noreset +extension GLX +extension XTEST \
    3> "$tmp/display" 2> "$tmp/xvfb.log" &
pids+=($!)
for _ in $(seq 100); do
    [ -s "$tmp/display" ] && break
    sleep 0.1
done
if [ ! -s "$tmp/display" ]; then
    echo "Xvfb did not start:" >&2
    cat "$tmp/xvfb.log" >&2
    exit 4
fi
DISPLAY=":$(tr -d '[:space:]' < "$tmp/display")"
export DISPLAY CLICK_VIRTUAL=1 CLICK_XLIB="$xlib"

LD_LIBRARY_PATH="$xlib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" openbox --config-file "$XDG_CONFIG_HOME/openbox/rc.xml" 2> "$tmp/wm.log" &
pids+=($!)
sleep 0.7

"$@"
