# GPL-2.0-or-later. Sourced by the login shell only after normal PAM login.
if [ -d /run/avb-local-setup ] && [ "$(tty 2>/dev/null)" = /dev/tty3 ]; then
    exec sudo /usr/local/sbin/avb-config
fi
