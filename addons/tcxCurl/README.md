# tcxCurl

Public C++ names live in `tcx::curl`. Compatibility names are deprecated and will be removed in v1.0.0.

```cpp
void tcApp::setup() { tcx::curl::HttpClient client; }
```

HTTPS client addon for TrussC, powered by [libcurl](https://curl.se/libcurl/).

## Connection reuse

On desktop, requests made through the same `HttpClient` reuse idle connections,
so polling the same server over HTTPS skips the TCP and TLS handshake after the
first request. Keep one client for repeated requests instead of creating one per
request. This works from several threads at once. Each internal handle keeps at
most five idle connections, reused for up to 118 seconds; destroying the client
closes them.

```cpp
// tcApp.h
tcx::curl::HttpClient client;   // a member, not a local: its connections are reused
```

## When to use tcxCurl

TrussC includes [cpp-httplib](https://github.com/yhirose/cpp-httplib) for HTTP communication (used internally by the MCP server). However, **cpp-httplib only supports HTTPS via OpenSSL**, which is not bundled with TrussC.

Use **tcxCurl** when you need:
- **HTTPS** connections (TLS/SSL)
- File uploads (multipart)
- Communication with external APIs that require HTTPS

If you only need plain **HTTP**, you can use `httplib::Client` directly from `<impl/httplib.h>` without any addon.

## Platform Setup

| Platform | libcurl | 備考 |
|----------|---------|------|
| **macOS** | システム同梱 | 追加インストール不要 |
| **Linux** | `sudo apt install libcurl4-openssl-dev` | |
| **Windows** | **自動ダウンロード** | CMake の FetchContent で curl をソースからビルド（Schannel 使用） |

On Windows the bundled libcurl is built HTTP(S)-only; other platforms use the system libcurl with its own protocol set.

Windows同梱のlibcurlはHTTP(S)専用で、他のプラットフォームはシステムのlibcurlが対応するプロトコルを使用します。

### Windows での動作

Windows では `find_package(CURL)` が失敗した場合、CMake が自動的に libcurl（バージョンは [docs/LICENSE.md](../../docs/LICENSE.md#third-party-libraries)）をダウンロードしてスタティックライブラリとしてビルドします。TLS には Windows ネイティブの **Schannel** を使用するため、OpenSSL のインストールは不要です。

手動で curl をインストールする場合は vcpkg も使えます:

```bash
vcpkg install curl:x64-windows
cmake -DCMAKE_TOOLCHAIN_FILE=[vcpkg root]/scripts/buildsystems/vcpkg.cmake ..
```

Windows では既定で OS の証明書ストアを使用し、失効確認はブラウザと同様に best-effort で行います。`setTlsCACertificate()` で PEM を指定すると、その PEM が OS の証明書ストアを置き換え、失効確認は引き続き best-effort で行います。証明書とホスト名の検証は常に有効です。

### WASM (Emscripten)

Web uses JavaScript `fetch` with the same synchronous C++ calls. Asyncify
suspends the caller and blocks frame progress until completion (30-second default
request timeout; uploads use 600 seconds). Start requests from a normal app
callback. A request from a callback entered during an existing Asyncify wait
fails immediately with status 0 and an error naming the active wait; retry from
a later normal callback.

```cpp
void tcApp::keyPressed(int) { tcx::curl::HttpClient http; auto response = http.get("https://api.example.com/data"); }
```

The server must allow the page's origin through CORS. HTTPS pages cannot call
HTTP URLs (mixed content); use an HTTPS server for a deployed HTTPS page.
Failures return status 0 and error text naming CORS as a possible cause.

```cpp
void tcApp::setup() { tcx::curl::HttpClient http; auto response = http.get("https://api.example.com/data"); }
```

Anything shipped in a Web build is readable by its users. Keep API keys on a
server and call that server from the browser. There is no client API that makes
a shipped key secret.

On Web, `setVerbose(true)` logs one Warning per call ("verbose mode has no effect
on Web") and the request proceeds normally; use browser developer tools to debug.
Custom CA certificates and `setFollowRedirects(false)` cannot be honored by the
browser. Each affected call fails before sending and logs one Warning listing
the unsupported options; use browser certificate settings and the default redirect
setting instead. If verbose is also enabled, its notice shares that same Warning.

```cpp
void tcApp::setup() { tcx::curl::HttpClient http; http.setFollowRedirects(true); auto response = http.get("https://api.example.com/data"); }
```

Browsers control redirects, forbidden request headers, cookies, TLS and CORS.
Their redirect policies differ from native's five-hop and credential filtering
rules. Only the final decoded response body can be counted; intermediate bodies
and compressed wire bytes are not exposed by fetch. The body is streamed and
aborted past `setResponseLimit()` without trusting Content-Length; exposed
response metadata is limited to 64 KiB. HttpResponse has no response-header
accessor on any backend. GET/HEAD bodies and browser-forbidden methods are
rejected by fetch with status 0 rather than silently dropping the body.

```cpp
void tcApp::setup() { tcx::curl::HttpClient http; http.setResponseLimit(1024 * 1024); auto response = http.get("https://api.example.com/data"); }
```

`uploadFile()` uploads a file from Emscripten's virtual filesystem as a multipart
field named `file`. Worker-thread consumers are outside this Web implementation.

## Usage

```cpp
#include <TrussC.h>
#include <tcxCurl.h>

using namespace tc;
using namespace tcx;

// Create client
tcx::curl::HttpClient client;
client.setBaseUrl("https://api.example.com");

// GET
auto res = client.get("/endpoint");
if (res.ok()) {
    auto data = res.json();  // nlohmann::json
}

// POST JSON
auto res = client.post("/endpoint", json{{"key", "value"}});

// Bearer token authentication
client.setBearerToken("your-token-here");

// Custom headers
client.addHeader("X-Custom", "value");

// File upload (multipart)
auto res = client.uploadFile("/upload", "/path/to/file.png");
```

### Devices with a self-signed certificate

Projectors, cameras, NAS boxes and similar devices often serve HTTPS with a
self-signed certificate that is not in the OS trust store. Give `tcx::curl::HttpClient`
that certificate (or the CA that signed it) as PEM text:

```cpp
tcx::curl::HttpClient http;
http.setBaseUrl("https://192.168.0.50");
http.setTlsCACertificate(loadTextFile("projector-ca.pem"));  // PEM; "" = OS default store
auto res = http.get("/api/status");
```

- The server certificate and host name are still verified. While a PEM is
  set, it is the only trust source: the OS default store is not used.
- `request()`, the typed helpers and `uploadFile()` all use it.
- On Windows, revocation is checked best-effort while a PEM is set, so a
  certificate without a CRL/OCSP URL is accepted.
- If the libcurl in use cannot take a PEM from memory (`CURLOPT_CAINFO_BLOB`,
  libcurl 7.77.0+ with a TLS backend that supports it), the request fails and
  `res.error` says so.
- Android: a request with a CA set fails with `res.error` for now.
- There is no option to turn verification off.

## API

### `tcx::curl::HttpClient`

| Method | Description |
|--------|-------------|
| `setBaseUrl(url)` | Set base URL for all requests |
| `get(path)` | GET request |
| `post(path, json)` | POST with JSON body |
| `postRaw(path, body, contentType)` | POST with raw body |
| `del(path)` | DELETE request |
| `uploadFile(path, filePath)` | Multipart file upload |
| `setResponseLimit(bytes)` | Set per-client response limit (default 64 MiB) |
| `setFollowRedirects(follow)` | Follow redirects by default; `false` returns the 3xx response |
| `setBearerToken(token)` | Set Bearer authentication |
| `addHeader(key, value)` | Add custom header |
| `clearHeaders()` | Remove all custom headers |
| `setTlsCACertificate(pem)` | Verify the server against this PEM instead of the OS store (`""` = OS store) |
| `isReachable()` | Check if server responds |

### `tcx::curl::HttpResponse`

| Member | Description |
|--------|-------------|
| `statusCode` | HTTP status code (0 if connection failed) |
| `body` | Response body as string |
| `error` | Error message (empty on success) |
| `ok()` | `true` if status is 2xx |
| `json()` | Parse body as JSON |

### Response limits

`setResponseLimit(size_t bytes)` sets a per-client limit, default **64 MiB
(67,108,864 bytes)**. It covers the whole request, including intermediate
redirect bodies and upload replies, and counts decoded bytes. Wire bytes are
independently limited to the same value. The bound exists because a server
controls the response size. Exceeding it fails the whole response:
`statusCode` is 0, `body` is empty and `error` is set. The first body-limit loss
logs one Warning shared across clients; subsequent losses still fail.
Passing 0 preserves the previous limit and logs a once-only Warning shared
across clients.

Storage grows only with what arrives. Peak initialized payload is about the
response size on desktop and about twice on Android. Desktop allocated/reserved
capacity can temporarily approach twice the response size during final copying;
these figures exclude backend networking allocations and allocator retention.
There is no stream-to-file API yet. On Web the final decoded body is bounded;
Android multipart upload remains unsupported.

レスポンス上限はクライアントごとに既定64 MiBです。超過時は全体が失敗します。Webでは最終レスポンスのデコード済み本文に適用されます。

### Redirects

Redirects are followed by default on every backend (**v0.8 change**).
On native, call `setFollowRedirects(false)` to receive the 3xx itself. Web rejects
that setting and uses browser redirects. On native, at most **5 redirects** are followed, with targets limited to
`http` and `https` and no `https` to `http` downgrade.

When the origin changes (scheme, host, port or IPv6 zone), these credential
headers are omitted for the remaining hops of that request: `Authorization`,
`Proxy-Authorization`, `X-Api-Key`, `Api-Key`, `X-Auth-Token`, `Cookie`.

v0.8からリダイレクトを既定で追跡します。`setFollowRedirects(false)`で3xxを受け取れます。

### Request headers

Header names are trimmed of surrounding ASCII whitespace and must be valid
HTTP field names. Values must not contain CR, LF or NUL. An invalid header
fails the request with `response.error` set, `statusCode` 0 and an empty body;
nothing is sent. Names and values share one Warning per client, logged on its
first invalid-header request. This also applies to `setBearerToken()` and the
Content-Type argument sent with a request body, including on Web.

ヘッダー名は前後の空白を除去して検証します。不正な名前やCR・LF・NULを含む値は送信前に失敗します。

### JSON responses

`response.json()` parses the response with nlohmann JSON. Empty or invalid JSON
returns an empty object. Parsing does not change the
response's status, body or error. The response body limit still applies when
receiving data. There are no separate JSON input-size, depth, node-count or
working-memory caps.
The parsed document can use many times the response body's memory. Apps
receiving large untrusted JSON should lower `setResponseLimit()`.

JSON の入力サイズ・深さ・ノード数・作業メモリに独自の上限はありません。
空または不正な JSON は空のオブジェクトを返します。
受信時のレスポンス本文の上限は引き続き適用されます。
解析後のドキュメントはレスポンス本文の何倍ものメモリを使用することがあります。
信頼できない大きな JSON を受信するアプリは `setResponseLimit()` を小さくしてください。

JSON 입력 크기, 깊이, 노드 수, 작업 메모리에 별도 상한을 두지 않습니다.
비어 있거나 잘못된 JSON은 빈 객체를 반환합니다.
응답 본문을 수신할 때의 크기 상한은 계속 적용됩니다.
파싱된 문서는 응답 본문보다 몇 배나 많은 메모리를 사용할 수 있습니다.
신뢰할 수 없는 큰 JSON을 수신하는 앱은 `setResponseLimit()`을 낮춰야 합니다.
