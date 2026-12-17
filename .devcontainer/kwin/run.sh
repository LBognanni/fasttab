#!/usr/bin/env bash
# Run the KWin development image with a render node, never a desktop socket.
set -euo pipefail

root=$(cd "$(dirname "$0")/../.." && pwd)
node=${RENDER_NODE:-/dev/dri/renderD128}
args=(--rm --network none --device="$node" --group-add "$(stat -c %g "$node")"
      -v "$root:/src:ro" -w /src)

# The render node alone isn't enough for proprietary NVIDIA GBM. Bind only
# the matching host graphics libraries on the supported KDE neon layout.
driver=$(readlink -f "/sys/class/drm/${node##*/}/device/driver")
if [[ ${driver##*/} == nvidia ]]; then
    args+=(--device=/dev/nvidiactl --device="${NVIDIA_DEVICE:-/dev/nvidia0}" --device=/dev/nvidia-modeset)
    lib=/usr/lib/x86_64-linux-gnu
    version=$(basename "$(realpath "$lib/libEGL_nvidia.so.0")")
    version=${version#libEGL_nvidia.so.}
    for file in "$lib"/libEGL_nvidia.so.0 \
                "$lib"/libnvidia-{glcore,eglcore,glsi,gpucomp,tls}.so."$version" \
                "$lib"/libnvidia-{allocator,egl-gbm,egl-wayland}.so.1 \
                "$lib"/gbm/nvidia-drm_gbm.so \
                /usr/share/glvnd/egl_vendor.d/10_nvidia.json \
                /usr/share/egl/egl_external_platform.d/*nvidia_{wayland,gbm}.json; do
        source_file=$(realpath -e "$file")
        args+=(-v "$source_file:$file:ro")
    done
fi

exec docker run "${args[@]}" fasttab-kwin-dev "$@"
