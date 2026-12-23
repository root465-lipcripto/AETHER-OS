# Source this file from Bash to enable the AETHER development launcher.
if [[ -z "${BASH_VERSION:-}" ]]; then
    echo "aether-env.sh requiere Bash" >&2
    return 1
fi
export AETHER_OS_ROOT="${AETHER_OS_ROOT:-$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)}"
alias aether='"$AETHER_OS_ROOT/scripts/aether-launch"'
