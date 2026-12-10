#include "broker/server.h"

#include <csignal>

#include <boost/asio/as_tuple.hpp>
#include <boost/asio/awaitable.hpp>
#include <boost/asio/co_spawn.hpp>
#include <boost/asio/detached.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/signal_set.hpp>
#include <boost/asio/ssl.hpp>
#include <boost/asio/strand.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <boost/beast/websocket.hpp>
#include <boost/beast/websocket/ssl.hpp>

#include <atomic>
#include <chrono>
#include <fstream>
#include <optional>
#include <sstream>
#include <thread>
#include <vector>

#include "base/log.h"
#include "broker/http.h"
#include "broker/session.h"

namespace astra::broker {
namespace {

namespace net = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
namespace websocket = beast::websocket;
using tcp = net::ip::tcp;
using namespace std::chrono_literals;

constexpr auto kAwait = net::as_tuple(net::use_awaitable);
using Request = http::request<http::string_body>;
using Response = http::response<http::string_body>;
using PlainStream = beast::tcp_stream;
using TlsStream = net::ssl::stream<beast::tcp_stream>;

struct Shared {
  Config config;
  std::unique_ptr<engine::EngineHost> engine;
  bool tls = false;
  std::atomic<std::size_t> connections{0};
};

struct ConnectionSlot {
  explicit ConnectionSlot(Shared& s) : shared(s) {}
  ~ConnectionSlot() { shared.connections.fetch_sub(1); }
  ConnectionSlot(const ConnectionSlot&) = delete;
  ConnectionSlot& operator=(const ConnectionSlot&) = delete;
  Shared& shared;
};

Response makeResponse(const Request& req, http::status status, std::string_view contentType, std::string body,
                      bool tls, bool immutableAsset = false) {
  Response res{status, req.version()};
  res.set(http::field::server, "astracad");
  res.set(http::field::content_type, contentType);
  for (const auto& [name, value] : securityHeaders(tls, immutableAsset)) res.set(name, value);
  res.keep_alive(req.keep_alive());
  if (req.method() == http::verb::head) {
    res.content_length(body.size());
  } else {
    res.body() = std::move(body);
    res.prepare_payload();
  }
  return res;
}

Response respond(const Shared& shared, const Request& req) {
  const bool tls = shared.tls;
  if (req.method() != http::verb::get && req.method() != http::verb::head) {
    Response res = makeResponse(req, http::status::method_not_allowed, "text/plain; charset=utf-8",
                                "Method not allowed.\n", tls);
    res.set(http::field::allow, "GET, HEAD");
    return res;
  }
  const std::string_view target(req.target().data(), req.target().size());
  if (target == "/healthz") return makeResponse(req, http::status::ok, "text/plain; charset=utf-8", "ok\n", tls);
  if (shared.config.mode == Mode::Server) {
    if (const auto file = resolveStatic(shared.config.staticDir, target)) {
      // Reading through rdbuf() changes the stream; the check misjudges it.
      std::ifstream in(*file, std::ios::binary);  // NOLINT(misc-const-correctness)
      if (in) {
        std::ostringstream body;
        body << in.rdbuf();
        const bool immutable = target.rfind("/assets/", 0) == 0;
        return makeResponse(req, http::status::ok, mimeType(*file), body.str(), tls, immutable);
      }
    }
  }
  return makeResponse(req, http::status::not_found, "text/plain; charset=utf-8", "Not found.\n", tls);
}

template <class Stream>
net::awaitable<void> runWebSocket(Shared& shared, Stream stream, Request req) {
  const std::string_view target(req.target().data(), req.target().size());
  const auto originField = req[http::field::origin];
  const auto hostField = req[http::field::host];
  const bool allowed =
      target == "/ws" && originAllowed(shared.config, std::string_view(originField.data(), originField.size()),
                                       std::string_view(hostField.data(), hostField.size()), shared.tls);
  if (!allowed) {
    log::warn("ws_refused", {{"reason", std::string_view(target == "/ws" ? "origin" : "target")}});
    Response res = makeResponse(req, http::status::forbidden, "text/plain; charset=utf-8", "Forbidden.\n", shared.tls);
    res.keep_alive(false);
    co_await http::async_write(stream, res, kAwait);
    co_return;
  }

  websocket::stream<Stream> ws(std::move(stream));
  ws.read_message_max(shared.config.maxMessageBytes);
  ws.binary(true);
  // Until the client authenticates, the connection may idle for 10 s at most.
  beast::get_lowest_layer(ws).expires_never();
  ws.set_option(websocket::stream_base::timeout{10s, 10s, false});
  ws.set_option(websocket::stream_base::decorator(
      [](websocket::response_type& res) { res.set(http::field::server, "astracad"); }));
  if (auto [ec] = co_await ws.async_accept(req, kAwait); ec) co_return;

  Session session(shared.config, *shared.engine);
  beast::flat_buffer buffer;
  bool relaxed = false;
  for (;;) {
    buffer.clear();
    auto [ec, n] = co_await ws.async_read(buffer, kAwait);
    if (ec) co_return;
    if (!ws.got_binary()) {
      co_await ws.async_close(websocket::close_code::unknown_data, kAwait);
      co_return;
    }
    const auto data = buffer.cdata();
    Reply reply = session.onMessage({static_cast<const std::uint8_t*>(data.data()), data.size()});
    if (!reply.bytes.empty()) {
      auto [wec, wn] = co_await ws.async_write(net::buffer(reply.bytes), kAwait);
      if (wec) co_return;
    }
    if (reply.close) {
      co_await ws.async_close(websocket::close_code::policy_error, kAwait);
      co_return;
    }
    if (session.authenticated() && !relaxed) {
      ws.set_option(websocket::stream_base::timeout::suggested(beast::role_type::server));
      relaxed = true;
    }
  }
}

template <class Stream>
net::awaitable<void> serveHttp(Shared& shared, Stream stream) {
  beast::flat_buffer buffer;
  for (;;) {
    http::request_parser<http::string_body> parser;
    parser.header_limit(16U * 1024U);
    parser.body_limit(std::uint64_t{16} * 1024U);
    beast::get_lowest_layer(stream).expires_after(30s);
    auto [ec, n] = co_await http::async_read(stream, buffer, parser, kAwait);
    if (ec) co_return;
    Request req = parser.release();
    if (websocket::is_upgrade(req)) {
      co_await runWebSocket(shared, std::move(stream), std::move(req));
      co_return;
    }
    // Not reached after the move above: that branch ends in co_return, which
    // cppcheck does not model.
    // cppcheck-suppress accessMoved
    Response res = respond(shared, req);
    const bool keepAlive = res.keep_alive();
    auto [wec, wn] = co_await http::async_write(stream, res, kAwait);
    if (wec || !keepAlive) co_return;
  }
}

net::awaitable<void> connection(Shared& shared, net::ssl::context* tls, tcp::socket socket) {
  const ConnectionSlot slot(shared);
  beast::error_code ignored;
  socket.set_option(tcp::no_delay(true), ignored);
  if (tls != nullptr) {
    TlsStream stream(std::move(socket), *tls);
    beast::get_lowest_layer(stream).expires_after(30s);
    if (auto [ec] = co_await stream.async_handshake(net::ssl::stream_base::server, kAwait); ec) co_return;
    co_await serveHttp(shared, std::move(stream));
  } else {
    co_await serveHttp(shared, PlainStream(std::move(socket)));
  }
}

}  // namespace

struct Server::Impl {
  Shared shared;
  net::io_context ioc;
  tcp::acceptor acceptor{ioc};
  std::optional<net::ssl::context> tls;
  std::optional<net::signal_set> signals;

  net::awaitable<void> acceptLoop() {
    for (;;) {
      auto [ec, socket] = co_await acceptor.async_accept(net::make_strand(ioc), kAwait);
      if (ec == net::error::operation_aborted) co_return;
      if (ec) continue;
      if (shared.connections.fetch_add(1) >= shared.config.maxConnections) {
        shared.connections.fetch_sub(1);
        continue;  // socket closes on scope exit
      }
      auto executor = socket.get_executor();
      net::co_spawn(executor, connection(shared, tls ? &*tls : nullptr, std::move(socket)),
                    [](const std::exception_ptr& e) {
                      if (e) log::error("connection_exception");
                    });
    }
  }
};

Server::Server(Config config, std::unique_ptr<engine::EngineHost> engine) : impl_(std::make_unique<Impl>()) {
  impl_->shared.config = std::move(config);
  impl_->shared.engine = std::move(engine);
}

Server::~Server() = default;

Result<std::uint16_t> Server::start() {
  const Config& cfg = impl_->shared.config;
  beast::error_code ec;
  const net::ip::address address = net::ip::make_address(cfg.bindAddress, ec);
  if (ec) return Error{ErrorCode::InvalidInput, "The bind address is not a valid IP address.", "bind address"};

  const bool haveTls = !cfg.tlsCert.empty() || !cfg.tlsKey.empty();
  if (cfg.mode == Mode::Sidecar) {
    // The desktop sidecar is loopback-only, always (SECURITY.md D-S1).
    if (!address.is_loopback()) {
      return Error{ErrorCode::Denied, "The desktop core only listens on the loopback interface.", "sidecar bind"};
    }
    if (haveTls) return Error{ErrorCode::InvalidInput, "TLS options do not apply to the desktop core.", "sidecar tls"};
  } else if (!address.is_loopback() && (cfg.tlsCert.empty() || cfg.tlsKey.empty())) {
    // Server mode requires TLS on every non-loopback listener (SECURITY.md S-S4).
    return Error{ErrorCode::Denied,
                 "A TLS certificate and key are required to listen on a non-loopback address.", "server tls"};
  }

  if (haveTls) {
    if (cfg.tlsCert.empty() || cfg.tlsKey.empty()) {
      return Error{ErrorCode::InvalidInput, "Both a TLS certificate and a key are required.", "tls pair"};
    }
    net::ssl::context& ctx = impl_->tls.emplace(net::ssl::context::tls_server);
    ctx.set_options(net::ssl::context::default_workarounds | net::ssl::context::no_sslv2 |
                    net::ssl::context::no_sslv3 | net::ssl::context::no_tlsv1 | net::ssl::context::no_tlsv1_1 |
                    net::ssl::context::single_dh_use);
    ctx.use_certificate_chain_file(cfg.tlsCert.string(), ec);
    if (ec) return Error{ErrorCode::Io, "The TLS certificate could not be loaded.", "tls cert"};
    ctx.use_private_key_file(cfg.tlsKey.string(), net::ssl::context::pem, ec);
    if (ec) return Error{ErrorCode::Io, "The TLS private key could not be loaded.", "tls key"};
    impl_->shared.tls = true;
  }

  const tcp::endpoint endpoint(address, cfg.port);
  impl_->acceptor.open(endpoint.protocol(), ec);
  if (ec) return Error{ErrorCode::Io, "Could not open a listening socket.", "open"};
  impl_->acceptor.set_option(net::socket_base::reuse_address(true), ec);
  impl_->acceptor.bind(endpoint, ec);
  if (ec) return Error{ErrorCode::Io, "Could not bind the listening address.", "bind"};
  impl_->acceptor.listen(net::socket_base::max_listen_connections, ec);
  if (ec) return Error{ErrorCode::Io, "Could not listen on the socket.", "listen"};
  const std::uint16_t port = impl_->acceptor.local_endpoint(ec).port();
  net::co_spawn(impl_->ioc, impl_->acceptLoop(), net::detached);
  return port;
}

void Server::stopOnTerminationSignals() {
  // Asio's signal_set does only async-signal-safe work in the handler and
  // completes on the io_context. Calling io_context::stop() directly from a
  // signal handler can deadlock when the signal interrupts a thread that
  // holds the scheduler lock (observed as an intermittent hang on SIGTERM).
  net::signal_set& signals = impl_->signals.emplace(impl_->ioc, SIGINT, SIGTERM);
  signals.async_wait([this](const boost::system::error_code& ec, int /*signal*/) {
    if (!ec) impl_->ioc.stop();
  });
}

void Server::run(unsigned threads) {
  std::vector<std::thread> pool;
  for (unsigned i = 1; i < threads; ++i) pool.emplace_back([this] { impl_->ioc.run(); });
  impl_->ioc.run();
  for (auto& t : pool) t.join();
}

void Server::stop() { impl_->ioc.stop(); }

}  // namespace astra::broker
