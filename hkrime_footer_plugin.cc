#include "hkrime_footer_plugin.h"

#include <sys/socket.h>
#include <sys/time.h>
#include <sys/un.h>
#include <unistd.h>

#include <atomic>
#include <cstring>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace {

std::atomic<uint64_t> g_next_rpc_id{1};

std::string JsonEscape(const std::string& s) {
  std::string out;
  out.reserve(s.size() + 8);
  for (unsigned char c : s) {
    switch (c) {
      case '"':  out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (c < 0x20) {
          char buf[8];
          g_snprintf(buf, sizeof(buf), "\\u%04x", c);
          out += buf;
        } else {
          out.push_back(static_cast<char>(c));
        }
        break;
    }
  }
  return out;
}

// Lightweight JSON string field extractor (sufficient for flat RFC-0003 `result` object).
bool ExtractJsonString(const std::string& json, const char* key, std::string* out) {
  const std::string pat = std::string("\"") + key + "\"";
  size_t pos = json.find(pat);
  if (pos == std::string::npos) return false;
  pos = json.find(':', pos + pat.size());
  if (pos == std::string::npos) return false;
  ++pos;
  while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t')) ++pos;
  if (pos >= json.size() || json[pos] != '"') return false;
  ++pos;
  std::string val;
  while (pos < json.size()) {
    char c = json[pos++];
    if (c == '"') {
      *out = std::move(val);
      return true;
    }
    if (c == '\\' && pos < json.size()) {
      char esc = json[pos++];
      switch (esc) {
        case '"':  val.push_back('"'); break;
        case '\\': val.push_back('\\'); break;
        case '/':  val.push_back('/'); break;
        case 'n':  val.push_back(' '); break;
        case 'r':  break;
        case 't':  val.push_back(' '); break;
        case 'u':
          if (pos + 4 <= json.size()) {
            unsigned int cp = 0;
            for (int k = 0; k < 4; ++k) {
              char h = json[pos++];
              cp <<= 4;
              if (h >= '0' && h <= '9') cp |= static_cast<unsigned int>(h - '0');
              else if (h >= 'a' && h <= 'f') cp |= static_cast<unsigned int>(h - 'a' + 10);
              else if (h >= 'A' && h <= 'F') cp |= static_cast<unsigned int>(h - 'A' + 10);
            }
            char utf8[6];
            gint len = g_unichar_to_utf8(static_cast<gunichar>(cp), utf8);
            if (len > 0) val.append(utf8, static_cast<size_t>(len));
          }
          break;
        default:
          val.push_back(esc);
          break;
      }
    } else {
      val.push_back(c);
    }
  }
  return false;
}

// Extract up to max_items `"text"` strings inside `"suggestions": [ ... ]`.
void ExtractSuggestions(const std::string& json, std::vector<std::string>* out, size_t max_items) {
  out->clear();
  size_t pos = json.find("\"suggestions\"");
  if (pos == std::string::npos) return;
  size_t lb = json.find('[', pos);
  if (lb == std::string::npos) return;
  size_t rb = json.find(']', lb + 1);
  if (rb == std::string::npos) rb = json.size();
  size_t cur = lb + 1;
  while (cur < rb && out->size() < max_items) {
    size_t tpos = json.find("\"text\"", cur);
    if (tpos == std::string::npos || tpos >= rb) break;
    std::string val;
    if (ExtractJsonString(json.substr(tpos, rb - tpos), "text", &val) && !val.empty()) {
      out->push_back(std::move(val));
    }
    cur = tpos + 6;
  }
}

struct QueryJob {
  std::string socket_path;
  guint timeout_ms = 2500;
  uint64_t req_generation = 0;
  std::string payload;
  HkrimeFooterPluginCallback cb = nullptr;
  gpointer user_data = nullptr;
  GDestroyNotify destroy_notify = nullptr;

  gboolean ok = FALSE;
  std::string text;
  std::string badge;
  std::string commit_text;
  std::vector<std::string> suggestions;
};

gboolean DeliverOnMainLoop(gpointer data) {
  auto* job = static_cast<QueryJob*>(data);
  if (job->cb) {
    const char* ptrs[HKRIME_FOOTER_MAX_SUGGESTIONS] = {nullptr};
    guint n = 0;
    for (const auto& s : job->suggestions) {
      if (n >= HKRIME_FOOTER_MAX_SUGGESTIONS) break;
      ptrs[n++] = s.c_str();
    }
    job->cb(job->user_data, job->req_generation, job->ok,
            job->text.c_str(), job->badge.c_str(), job->commit_text.c_str(),
            ptrs, n);
  }
  if (job->destroy_notify && job->user_data) {
    job->destroy_notify(job->user_data);
  }
  delete job;
  return G_SOURCE_REMOVE;
}

void RunQueryWorker(QueryJob* job) {
  int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (fd >= 0) {
    timeval tv{};
    tv.tv_sec = static_cast<time_t>(job->timeout_ms / 1000u);
    tv.tv_usec = static_cast<suseconds_t>((job->timeout_ms % 1000u) * 1000u);
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    sockaddr_un addr{};
    addr.sun_family = AF_UNIX;
    if (job->socket_path.size() < sizeof(addr.sun_path)) {
      std::strncpy(addr.sun_path, job->socket_path.c_str(), sizeof(addr.sun_path) - 1);
      if (::connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0) {
        const ssize_t wn = ::write(fd, job->payload.data(), job->payload.size());
        if (wn == static_cast<ssize_t>(job->payload.size())) {
          std::string resp;
          char buf[2048];
          ssize_t rn = 0;
          while ((rn = ::read(fd, buf, sizeof(buf))) > 0) {
            resp.append(buf, static_cast<size_t>(rn));
            if (resp.find('\n') != std::string::npos || resp.size() > 32768) break;
          }
          if (!resp.empty()) {
            size_t rpos = resp.find("\"result\"");
            std::string sub = (rpos != std::string::npos) ? resp.substr(rpos) : resp;
            ExtractJsonString(sub, "text", &job->text);
            ExtractJsonString(sub, "badge", &job->badge);
            ExtractJsonString(sub, "commit_text", &job->commit_text);
            ExtractSuggestions(sub, &job->suggestions, HKRIME_FOOTER_MAX_SUGGESTIONS);
            job->ok = !job->text.empty();
          }
        }
      }
    }
    ::close(fd);
  }
  g_idle_add(DeliverOnMainLoop, job);
}

}  // namespace

extern "C" gboolean hkrime_footer_plugin_query_async(
    const char* socket_path,
    guint timeout_ms,
    uint64_t req_generation,
    const HkCandidateContext* ctx,
    HkrimeFooterPluginCallback cb,
    gpointer user_data,
    GDestroyNotify destroy_notify) {
  if (!socket_path || !*socket_path || !ctx || !cb) {
    if (destroy_notify && user_data) destroy_notify(user_data);
    return FALSE;
  }
  // RFC-0003 hard privacy gate: never transmit context in private mode.
  if (ctx->is_private) {
    if (destroy_notify && user_data) destroy_notify(user_data);
    return FALSE;
  }

  auto* job = new QueryJob();
  job->socket_path = socket_path;
  job->timeout_ms = (timeout_ms < 200u) ? 200u : ((timeout_ms > 10000u) ? 10000u : timeout_ms);
  job->req_generation = req_generation;
  job->cb = cb;
  job->user_data = user_data;
  job->destroy_notify = destroy_notify;

  const uint64_t rpc_id = g_next_rpc_id.fetch_add(1, std::memory_order_relaxed);
  std::ostringstream os;
  os << "{\"jsonrpc\":\"2.0\",\"id\":" << rpc_id
     << ",\"method\":\"footer.query\",\"params\":{"
     << "\"generation\":" << req_generation
     << ",\"trigger\":\"manual\""
     << ",\"mode\":\"" << (ctx->is_composing ? "composing" : "post_commit") << "\""
     << ",\"timeout_ms\":" << job->timeout_ms
     << ",\"context\":{"
     << "\"schema_id\":\"" << JsonEscape(ctx->schema_id ? ctx->schema_id : "") << "\""
     << ",\"raw_input\":\"" << JsonEscape(ctx->raw_input ? ctx->raw_input : "") << "\""
     << ",\"preedit\":\"" << JsonEscape(ctx->preedit ? ctx->preedit : "") << "\""
     << ",\"preceding_text\":\"" << JsonEscape(ctx->preceding_text ? ctx->preceding_text : "") << "\""
     << ",\"candidate_index\":" << ctx->candidate_index
     << ",\"raw_text\":\"" << JsonEscape(ctx->raw_text ? ctx->raw_text : "") << "\""
     << ",\"display_text\":\"" << JsonEscape(ctx->display_text ? ctx->display_text : "") << "\""
     << ",\"reading\":\"" << JsonEscape(ctx->reading ? ctx->reading : "") << "\""
     << ",\"comment\":\"" << JsonEscape(ctx->comment ? ctx->comment : "") << "\""
     << ",\"top_candidates\":[";
  for (uint32_t i = 0; i < ctx->top_candidate_count; ++i) {
    if (i > 0) os << ",";
    os << "\"" << JsonEscape(ctx->top_candidates[i] ? ctx->top_candidates[i] : "") << "\"";
  }
  os << "]}}}\n";
  job->payload = os.str();

  std::thread(RunQueryWorker, job).detach();
  return TRUE;
}
