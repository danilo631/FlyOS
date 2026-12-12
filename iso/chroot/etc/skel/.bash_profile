# FlyOS live — perfil do usuário
if [ -n "${BASH_VERSION:-}" ] && [ -f "$HOME/.bashrc" ]; then
    . "$HOME/.bashrc"
fi

# Inicia o FlyUI no primeiro console (autologin do live/instalado).
if [ "$(tty)" = "/dev/tty1" ] && [ -z "${WAYLAND_DISPLAY:-}" ]; then
    exec dbus-run-session -- flyui-session
fi
