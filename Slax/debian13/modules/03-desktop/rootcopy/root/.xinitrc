#!/bin/sh
# Apply Debian's X resources, user D-Bus environment and session setup for every account.
export DESKTOP_SESSION=slax
exec /etc/X11/Xsession /usr/bin/startfluxbox
