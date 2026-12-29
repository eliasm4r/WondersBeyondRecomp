#!/usr/bin/env bash
# Builds PokePark 2 Switch or PokePark Switch 2 on a Linux whose system is read-only: NixOS, Fedora Silverblue, Bazzite,
# SteamOS and others. Start it in a terminal:  bash switch/build-immutable.sh        (--help shows the options)
#
# Nothing is installed on the system itself. Podman or Docker, which most of these systems bring along, run a container:
# a small Fedora Linux of its own. build-linux.sh runs in there as it does on a normal Fedora. The container is kept for
# the next build; --remove deletes it.
cd "$(dirname "$0")/.." || exit 1

IMAGE="registry.fedoraproject.org/fedora:45"
NAME="pokepark-switch-build"

YES=no
TASK=build
for argument in "$@"; do
    case "$argument" in
        --yes) YES=yes ;;
        --check) [ "$TASK" = build ] && TASK=check ;;
        --remove) TASK=remove ;;
        --help|-h) TASK=help ;;
    esac
done

stop() {
    printf '\n%s\n' "$1"
    exit 1
}

agree() {
    [ "$YES" = yes ] && return 0
    local answer
    read -r -p "$1 [Y/n] " answer || return 1
    case "$answer" in ""|y|Y|yes|Yes) return 0 ;; *) return 1 ;; esac
}

# The lock below must not live on in a container that was started from here.
engine() {
    "${SUDO[@]}" "$ENGINE" "$@" 9>&-
}

find_engine() {
    SUDO=()
    for ENGINE in podman docker; do
        command -v "$ENGINE" >/dev/null 2>&1 && engine ps -q >/dev/null 2>&1 && return 0
    done
    if command -v docker >/dev/null 2>&1; then
        command -v sudo >/dev/null 2>&1 || stop "Docker is installed, but your user may not use it. Add yourself to the group \"docker\" or install Podman."
        echo
        echo "Docker is installed, but only the administrator may use it. Your computer may ask for your password."
        SUDO=(sudo)
        engine ps -q >/dev/null && return 0
        stop "Docker does not answer. Start it, for example with \"sudo systemctl start docker\", then start this script again."
    fi
    command -v podman >/dev/null 2>&1 && stop "Podman is installed but does not work. This shows why:  podman ps"
    if [ -e /etc/NIXOS ]; then
        stop "This needs Podman or Docker. Add this line to the settings of your NixOS (usually /etc/nixos/configuration.nix):

  virtualisation.podman.enable = true;

Then run \"sudo nixos-rebuild switch\" and start this script again."
    fi
    stop "This needs Podman or Docker. Install one of them the way your system installs programs, then start this script again."
}

if [ "$TASK" = help ]; then
    cat <<'EOF'
usage: bash switch/build-immutable.sh [options]

Builds PokePark 2 Switch or PokePark Switch 2 from your own disc image, European or American, on a Linux whose system is
read-only.
Everything the build needs is installed in a container. Without options it asks.

  --disc FILE        the disc image (.iso, .rvz or .wbfs)
  --game eur or usa  the European or the American version; normally the disc image decides
  --console 1 or 2   1 for Switch 1, 2 for Switch 2
  --output FOLDER    folder for the finished program, in your home folder
  --work FOLDER      folder for the build itself (needs about 1 GB), in your home folder
  --jobs NUMBER      how many files to compile at once
  --yes              install without asking, and use the standard answers
  --check            only check what is installed
  --remove           delete the container with everything installed in it
EOF
    exit 0
fi

echo "PokePark 2 for the Switch: first what this computer needs."

project=$(pwd -P)
home=$(readlink -f "$HOME")
case "$project/" in
    "$home"/*) ;;
    *) stop "The project has to be in your home folder, because the container only writes there. It is in:
  $project
Move it, for example to ~/wonders-beyond-SW, then start the script again." ;;
esac

if command -v flock >/dev/null 2>&1; then
    exec 9>"${XDG_RUNTIME_DIR:-/tmp}/$NAME-$(id -u).lock"
    flock -n 9 || stop "This script is running in another window already. Wait until it is done there."
fi

find_engine
have_container() {
    engine container inspect "$NAME" >/dev/null 2>&1
}

if [ "$TASK" = remove ]; then
    have_container || stop "There is no container to remove."
    agree "Delete the container \"$NAME\" with the compiler and everything else installed in it? Your project folder stays." || stop "Nothing was deleted."
    engine rm -f "$NAME" >/dev/null || stop "The container could not be deleted. The lines above say why."
    engine rmi "$IMAGE" >/dev/null 2>&1 || echo "The Fedora image $IMAGE was kept, because something else uses it."
    echo "The container is deleted."
    exit 0
fi

if ! have_container; then
    [ "$TASK" = check ] && stop "There is no container yet, so nothing is installed. Start the script without --check."
    echo
    echo "Your system stays as it is. Everything the build needs goes into a container: a small Fedora Linux that runs beside"
    echo "your system with ${ENGINE^}. The compiler for the Switch from devkitPro and the Switch 2 packages from the ouncebrew"
    echo "project are installed in there. It takes about 2 GB. The build only writes in your home folder."
    echo "To delete it later:  bash switch/build-immutable.sh --remove"
    agree "Make the container and install everything in it now?" || stop "Nothing was installed. The build needs the container."
    # Home is in its usual place, so that every path is the same inside and outside. Everything else is there for reading, for
    # a disc image on another drive. Without label=disable SELinux forbids the container to touch the home folder.
    folders=(--mount "type=bind,source=$home,target=$home")
    [ "$HOME" = "$home" ] || folders+=(--mount "type=bind,source=$home,target=$HOME")
    engine run -d --name "$NAME" --network host --security-opt label=disable \
        --mount type=bind,source=/,target=/run/host,readonly,bind-propagation=rslave "${folders[@]}" "$IMAGE" sleep infinity >/dev/null || {
        engine rm -f "$NAME" >/dev/null 2>&1
        stop "The container could not be made. The lines above say why."
    }
else
    # Also ends a build that was left behind, for example when its window was closed.
    engine stop -t 1 "$NAME" >/dev/null 2>&1
    engine start "$NAME" >/dev/null || stop "The container does not start. The lines above say why.
You can delete it with  bash switch/build-immutable.sh --remove  and start again."
fi

# Finished files must belong to the person, not to the administrator. Podman and Docker without administrator rights take
# care of that: there the container's root is the person. Otherwise the build runs as a user with the person's number.
owner=$(engine exec "$NAME" stat -c %u "$home")
if [ "$owner" = 0 ]; then
    person=(--user 0:0)
elif [ "$owner" = "$(id -u)" ]; then
    person=(--user "$(id -u):$(id -g)")
    engine exec "$NAME" bash -c '
        set -e; umask 022
        command -v sudo >/dev/null || dnf install -y sudo
        getent group "$2" >/dev/null || groupadd -g "$2" builder
        getent passwd "$1" >/dev/null || useradd -M -u "$1" -g "$2" -d "$3" builder
        rm -f /etc/sudoers.d/builder
        echo "$(getent passwd "$1" | cut -d : -f 1) ALL=(ALL) NOPASSWD: ALL" >/etc/sudoers.d/builder
        chmod 440 /etc/sudoers.d/builder' \
        prepare "$(id -u)" "$(id -g)" "$home" || stop "The container could not be prepared. The lines above say why."
else
    engine stop -t 1 "$NAME" >/dev/null 2>&1
    stop "The container cannot use your home folder. Delete it with  bash switch/build-immutable.sh --remove  and start again."
fi

terminal=(-i)
[ -t 0 ] && terminal=(-i -t)

# Everything in one go, so that a long build does not end with a second question for the password. Some versions of Docker
# start programs with umask 0, which makes every new file writable for everyone. Programs like gpg become very slow with
# the huge number of open files some systems allow in containers, hence the ulimit.
"${SUDO[@]}" sh -c '
    trap : HUP INT TERM
    engine=$1; name=$2; shift 2
    "$engine" exec "$@"
    code=$?
    "$engine" stop -t 1 "$name" >/dev/null 2>&1
    exit $code' sh "$ENGINE" "$NAME" \
    "${terminal[@]}" "${person[@]}" --workdir "$project" -e HOME="$HOME" -e TERM="${TERM:-dumb}" -e LANG=C.UTF-8 -e WP_CONTAINER_FOLDERS="$home:$HOME" \
    "$NAME" bash -c 'umask 022; ulimit -n 65536 2>/dev/null; exec bash switch/build-linux.sh "$@"' build-linux.sh "$@"
