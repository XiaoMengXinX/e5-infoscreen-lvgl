#!/bin/sh
# Render only the simulator's LuCI page. The disposable OpenWrt instance has no network.
set -eu
cd "$(dirname "$0")/../.."
root="$PWD"
mkdir -p out/remote/luci
cd out/remote/luci

fetch() {
    if [ ! -f "$1" ]; then
        curl -fsSL --retry 2 "$2" -o "$1.part"
        mv "$1.part" "$1"
    fi
    echo "$3  $1" | shasum -a 256 -c -
}

fetch openwrt.tar.gz \
    https://downloads.openwrt.org/releases/25.12.5/targets/armsr/armv8/openwrt-25.12.5-armsr-armv8-rootfs.tar.gz \
    493336e176fdc1d6a377763e87a58c5854c24f51e83e586b209783e4bb648d42
fetch aurora.apk \
    https://github.com/eamonxg/luci-theme-aurora/releases/download/v1.4.0/luci-theme-aurora-1.4.0-r20260920.apk \
    05f9015e0a4e2859f6a153f69e472f2984481490d4ce6db19b8a41bba7264f1e
fetch zh.apk \
    https://downloads.openwrt.org/releases/25.12.5/packages/aarch64_generic/luci/luci-i18n-base-zh-cn-26.360.27089~eb5f9cd.apk \
    98e042c86852611d336f5b7eccb04c9b461ca9d776cc5ef0b4fb0b61c8814714

image=local/e5-luci-preview:25.12.5
docker image inspect "$image" >/dev/null 2>&1 ||
    docker image import --platform linux/arm64 openwrt.tar.gz "$image"
docker run --rm -i --network none --platform linux/arm64 \
    -v "$PWD/aurora.apk:/tmp/aurora.apk:ro" -v "$PWD/zh.apk:/tmp/zh.apk:ro" \
    -v "$root/luci-app-e5-remote/root/usr/share/luci/menu.d:/tmp/menu:ro" \
    "$image" /bin/sh -eu > preview.tar <<'OPENWRT'
cd /
apk extract --allow-untrusted /tmp/aurora.apk /tmp/zh.apk >&2
uci set luci.main.mediaurlbase=/luci-static/aurora
uci set luci.themes.Aurora=/luci-static/aurora
uci set luci.main.lang=zh_cn
uci commit luci
passwd -l root >&2
mkdir -p /var/run/ubus
ubusd >&2 &
ubus list >/dev/null 2>&1 || { sleep 1; ubus list >/dev/null; }
mv /usr/share/luci/menu.d /tmp/original
mkdir /usr/share/luci/menu.d
cp /tmp/menu/*.json /usr/share/luci/menu.d/
cat >/usr/share/luci/menu.d/preview.json <<'JSON'
{
    "admin": {"title":"管理","action":{"type":"firstchild"}},
    "admin/modem": {"title":"蜂窝","action":{"type":"firstchild"}},
    "admin/menu": {"action":{"type":"function","module":"luci.controller.admin.index","function":"action_menu"}},
    "admin/translations/*": {"action":{"type":"function","module":"luci.controller.admin.index","function":"action_translations"}}
}
JSON
export REQUEST_METHOD=GET SCRIPT_NAME=/cgi-bin/luci DOCUMENT_ROOT=/www SERVER_PROTOCOL=HTTP/1.1 REMOTE_ADDR=127.0.0.1
cd /www
render() {
    PATH_INFO="/admin/$1" ./cgi-bin/luci > /tmp/response
    grep -q '^Status: 200' /tmp/response || { cat /tmp/response >&2; exit 1; }
    sed '1,/^\r*$/d' /tmp/response > "$2"
}
render modem/remote preview.html
render menu menu.json
render translations/zh-cn translations.js
sed -i 's/>?</>E5 模拟器</g;s/title="?"/title="E5 模拟器"/g;s/ - ?<\/title>/ - E5 模拟器<\/title>/' preview.html
tar cf - preview.html menu.json translations.js luci-static/aurora luci-static/resources
OPENWRT
mkdir -p site
tar xf preview.tar -C site
