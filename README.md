# mosaic-libs

A monorepo of independent, small Mosaic libraries. Each package has its own
`mosaic.toml` and can be pulled alone with a `path` or `git` + `dir`
dependency; nothing requires checking out the whole repository unless you want
all packages.

| Package | What it provides | Native dependency |
| --- | --- | --- |
| `serde` | Serializer/Serialize contracts and formatting helpers | none |
| `json` | Owned JSON DOM, strict parser with escapes/Unicode, `serde.Serializer` writer | none |
| `toml` | Flat dotted-key TOML documents, comments/arrays/strings, `serde.Serializer` writer | none |
| `crypto` | Digest, hex, constant-time equality, BLAKE3 one-shot wrapper | `blake3` (`blake3.h`, `-lblake3`) |
| `sodium` | SHA-256, HMAC-SHA256, BLAKE2b generichash, secretbox, random bytes, verification | libsodium (`sodium.h`, `-lsodium`) |
| `tls` | Linear TLS client/server connections with certificate verification | GnuTLS (`gnutls/gnutls.h`, `-lgnutls`) |
| `http` | Zero-copy HTTP/1.1 parser/serializer, TCP client and server | none beyond C11 sockets (Winsock on Windows) |

`crypto` wraps the real BLAKE3 implementation, `sodium` binds libsodium's
public C API directly, and `tls` binds GnuTLS directly; none of them implements
cryptography in Mosaic. `http` contains its own HTTP/1.1 code and uses a small
socket portability adapter (`packages/http/src/http_socket.c`) for POSIX and
Windows sockets.

## Using packages

Pin one package (or several) in your `mosaic.toml`:

```toml
[dependencies]
json = { git = "https://github.com/SimaoMoreira5228/mosaic-libs", dir = "packages/json", branch = "main" }
toml = { git = "https://github.com/SimaoMoreira5228/mosaic-libs", dir = "packages/toml", branch = "main" }
sodium = { git = "https://github.com/SimaoMoreira5228/mosaic-libs", dir = "packages/sodium", branch = "main" }
```

Examples:

```mosaic
import json;
import json.parser;
import json.writer;
import std.alloc.tracking;

// parse into json.Value<A>, write with json.writer.stringify(&value, allocator)
// serde.Serialize works for Value, String and any custom type implementing it.
```

```mosaic
import crypto.blake3;

let digest = blake3.hash("hello".as_bytes());
// digest.as_bytes(), crypto.hex_encode(digest.as_bytes(), out[:])
```

```mosaic
import sodium;

let hash = sodium.sha256("payload".as_bytes());
let tag = sodium.hmac_sha256(key, "payload".as_bytes());
let sealed = sodium.secretbox_seal(message, nonce, key, out[:]);
```

```mosaic
import http;
import http.client;
import http.server;

// http.parse_request / http.parse_response work on byte_view inputs.
// http.client.get/request return an owned Reply with status/headers/body.
// http.server.listen/accept/read_request/respond handle one connection.
```

```mosaic
import tls;

let connection = tls.Connection.connect_with_ca(fd, c"example.com", c"/etc/ssl/certs/ca-certificates.crt");
// connection.read(buffer[:]) / connection.write(bytes) / connection.close()
```

## Building and testing

The repository root `mosaic.toml` is a test aggregator that depends on every
package:

```sh
mosaic test
mosaic fmt --check $(find packages tests -name '*.mos')
```

Install the native dependencies for the packages you use:

- Debian/Ubuntu: `libsodium-dev`, `libgnutls28-dev`
- Fedora: `libsodium-devel`, `gnutls-devel`
- BLAKE3: install `blake3.h` and `libblake3` (or build
  [BLAKE3](https://github.com/BLAKE3-team/BLAKE3) with CMake)

## Cross-compilation

The compiler target is selected with `--target <triple>` and `--sysroot <dir>`.
Libraries that wrap native dependencies need target headers and libraries in
the sysroot; `sodium` and `http` cross-compile to Windows when the bundled
MinGW sysroot contains libsodium (the HTTP adapter selects Winsock and its
manifest adds `link_flags_windows = ["-lws2_32"]`).

Language-level target checks are available as compile-time intrinsics:
`target_os()` (`linux`, `windows`, `darwin`, `freebsd`, `unknown`),
`target_arch()`, `target_libc()` (`musl`, `glibc`, `mingw`, `msvc`, `none`) and
`target_triple()`. C library manifests can add platform-specific linker flags
with `link_flags_windows`, `link_flags_linux`, `link_flags_darwin` and
`link_flags_freebsd`.

## License

Apache-2.0. See `LICENSE`.
