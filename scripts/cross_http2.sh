#!/usr/bin/env sh
set -eu

MOSAIC=${MOSAIC:-mosaic}
cd "$(dirname "$0")/.."
root=$(pwd)
work="${TMPDIR:-/tmp}/mosaic-http2-cross.$$"
cleanup() {
    rm -rf "$work"
}
trap cleanup EXIT HUP INT TERM

mkdir -p "$work/src"
cat > "$work/mosaic.toml" <<MANIFEST
[package]
name = "http2_cross"
sources = ["src"]

[dependencies]
http2 = { path = "$root/packages/http2" }
MANIFEST

cat > "$work/src/main.mos" <<'SOURCE'
module main;

import http2;
import std.alloc.vec;
import std.core.alloc;
import std.core.result;
import std.global;

fn main() {
    var client = http2.Client.new().unwrap();
    var server = http2.Server.new().unwrap();
    var scratch: vec.Vec<u8, global.Global> = vec.Vec.new_in(global.Global {});
    var fill: usize = 0;
    while fill < 256 {
        scratch.try_push(0).unwrap();
        fill += 1;
    }
    let stream = client.submit(
        "POST",
        "http",
        "example.test",
        "/echo",
        "text/plain",
        "body".as_bytes(),
    ).unwrap();
    while true {
        let count = client.send_pending(scratch.as_slice_mut()).unwrap();
        if count == 0 {
            break;
        }
        let chunk = unsafe { byte_view.from_parts(scratch.as_pointer(), count) };
        server.receive(chunk).unwrap();
    }
    if !server.has_message() {
        unreachable();
    }
    let request = server.take_request(global.Global {}).unwrap().unwrap();
    if request.stream_id != stream || request.path.len() != 5 {
        unreachable();
    }
    server.submit_response(request.stream_id, 201, "text/plain", "accepted".as_bytes()).unwrap();
    while true {
        let count = server.send_pending(scratch.as_slice_mut()).unwrap();
        if count == 0 {
            break;
        }
        let chunk = unsafe { byte_view.from_parts(scratch.as_pointer(), count) };
        client.receive(chunk).unwrap();
    }
    if !client.has_message() {
        unreachable();
    }
    let response = client.take_response(global.Global {}).unwrap().unwrap();
    if response.status != 201 || response.body.len() != 8 {
        unreachable();
    }
    client.close();
    server.close();
    print("http2-cross-ok");
}
SOURCE

(cd "$work" && "$MOSAIC" build --target x86_64-linux-musl -o probe-linux)
output=$("$work/probe-linux")
if [ "$output" != "http2-cross-ok" ]; then
    echo "musl HTTP/2 probe failed: $output" >&2
    exit 1
fi

(cd "$work" && "$MOSAIC" build --target x86_64-windows-gnu -o probe-windows.exe)
test -s "$work/probe-windows.exe"
if command -v wine >/dev/null 2>&1; then
    windows_output=$(cd "$work" && wine ./probe-windows.exe 2>/dev/null | tr -d "\r")
    if [ "$windows_output" != "http2-cross-ok" ]; then
        echo "windows HTTP/2 probe failed: $windows_output" >&2
        exit 1
    fi
fi
(cd "$work" && "$MOSAIC" build --target x86_64-darwin.13.0 -o probe-darwin)
test -s "$work/probe-darwin"
echo "http2 cross-target build ok"
