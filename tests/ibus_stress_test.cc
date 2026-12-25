// System-level stress & soak test for hkrime-ibus (hkrime-core + multi-schema + focus/session churn).
// Designed to run cleanly under Release AND AddressSanitizer/UBSan against real user schemas.

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "hkrime/core_c_api.h"

namespace {

size_t ReadVmRssKb() {
  std::ifstream f("/proc/self/status");
  std::string line;
  while (std::getline(f, line)) {
    if (line.rfind("VmRSS:", 0) == 0) {
      size_t kb = 0;
      std::sscanf(line.c_str() + 6, "%zu", &kb);
      return kb;
    }
  }
  return 0;
}

size_t CountOpenFds() {
  DIR* d = opendir("/proc/self/fd");
  if (!d) return 0;
  size_t n = 0;
  while (readdir(d) != nullptr) ++n;
  closedir(d);
  return n > 2 ? n - 2 : 0;
}

double Percentile(std::vector<double> v, double p) {
  if (v.empty()) return 0.0;
  std::sort(v.begin(), v.end());
  size_t idx = static_cast<size_t>((p / 100.0) * static_cast<double>(v.size() - 1));
  return v[std::min(idx, v.size() - 1)];
}

}  // namespace

int main(int argc, char** argv) {
  std::string data_dir = (argc > 1 && argv[1][0])
      ? std::string(argv[1])
      : (std::string(getenv("HOME") ? getenv("HOME") : "/tmp") + "/.config/ibus/hkrime");

  printf("[ibus-stress] data_dir=%s\n", data_dir.c_str());

  HkEngine* eng = hk_engine_create(data_dir.c_str(), data_dir.c_str());
  if (!eng) {
    fprintf(stderr, "FAIL: hk_engine_create failed\n");
    return 1;
  }
  if (!hk_engine_deploy(eng, false)) {
    fprintf(stderr, "FAIL: hk_engine_deploy failed\n");
    hk_engine_destroy(eng);
    return 1;
  }

  std::vector<std::string> schemas;
  const uint32_t scount = hk_engine_schema_count(eng);
  for (uint32_t i = 0; i < scount; ++i) {
    const char* sid = hk_engine_schema_id(eng, i);
    if (sid && *sid) schemas.emplace_back(sid);
  }
  if (schemas.empty()) {
    fprintf(stderr, "FAIL: no schemas loaded\n");
    hk_engine_destroy(eng);
    return 1;
  }
  printf("[ibus-stress] loaded %zu schemas\n", schemas.size());

  HkSession* sess = hk_session_create(eng, schemas.front().c_str());
  if (!sess) {
    fprintf(stderr, "FAIL: hk_session_create failed\n");
    hk_engine_destroy(eng);
    return 1;
  }
  // Keep stress test hermetic: private mode avoids mutating userdb while exercising full decode+neural paths.
  hk_session_set_flags(sess,
                       HK_FLAG_GRAMMAR | HK_FLAG_NEURAL_LM | HK_FLAG_EMOJI |
                           HK_FLAG_KAOMOJI | HK_FLAG_PRIVATE_MODE,
                       HK_FLAG_GRAMMAR | HK_FLAG_NEURAL_LM | HK_FLAG_EMOJI |
                           HK_FLAG_KAOMOJI | HK_FLAG_PRIVATE_MODE);

  const size_t rss_start = ReadVmRssKb();
  const size_t fd_start = CountOpenFds();

  // Stage 1: 48-key bursts, backspace storms, punctuation, English mix, pagination across all schemas.
  std::mt19937 rng(0x484B5249u);
  const char* bursts[] = {
      "cccccccccccccccccccccccccccccccccccccccccccccccc",
      "kkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkkk",
      "nikonkonjinkinthojiupuingakdenditsifeumaudun",
      "jitgedoncengipuingakvuisasensibuttung",
      "hellowordgithubcommitandroidibuswindows",
      "nihaoshijiezhongguorenminwansui",
      "ngabutsifonzezungduivakongsinsitkikizungfongqon",
  };
  std::vector<double> key_ms;
  key_ms.reserve(6000);

  for (size_t round = 0; round < 120; ++round) {
    const std::string& sid = schemas[round % schemas.size()];
    hk_session_select_schema(sess, sid.c_str());

    const char* seq = bursts[round % (sizeof(bursts) / sizeof(bursts[0]))];
    const size_t len = std::strlen(seq);
    for (size_t i = 0; i < len; ++i) {
      auto t0 = std::chrono::steady_clock::now();
      hk_session_key_event(sess, static_cast<uint32_t>(static_cast<unsigned char>(seq[i])), 0);
      const HkSnapshot* snap = hk_session_snapshot(sess, 16);
      auto t1 = std::chrono::steady_clock::now();
      key_ms.push_back(std::chrono::duration<double, std::milli>(t1 - t0).count());
      if (!snap) {
        fprintf(stderr, "FAIL: null snapshot during burst\n");
        return 2;
      }
      // Randomly poke deeper pagination (simulating PageDown)
      if ((i % 13) == 12 && snap->num_candidates > 0) {
        (void)hk_session_snapshot(sess, 64);
      }
    }
    // Partial select or backspace storm
    if ((round % 3) == 0) {
      hk_session_select_candidate(sess, 0);
      (void)hk_session_snapshot(sess, 16);
    } else if ((round % 3) == 1) {
      for (int b = 0; b < 24; ++b) {
        hk_session_key_event(sess, 0xFF08 /* BackSpace */, 0);
        (void)hk_session_snapshot(sess, 16);
      }
    }
    // Interleave focus boundary + reset storm (simulating Wayland 1ms focus flickers)
    for (int f = 0; f < 5; ++f) {
      hk_session_editor_boundary(sess);
      hk_session_reset(sess);
    }
  }

  // Stage 2: Random fuzz keyvals (including control keys, punctuation, out-of-range selections)
  for (int i = 0; i < 2000; ++i) {
    uint32_t op = rng() % 10;
    if (op < 6) {
      uint32_t ch = 'a' + (rng() % 26);
      hk_session_key_event(sess, ch, 0);
    } else if (op == 6) {
      hk_session_key_event(sess, 0xFF08, 0);
    } else if (op == 7) {
      hk_session_select_candidate(sess, rng() % 128);
    } else if (op == 8) {
      hk_session_key_event(sess, 0xFF1B /* Escape */, 0);
    } else {
      hk_session_key_event(sess, ',', 0);
    }
    (void)hk_session_snapshot(sess, 16);
  }
  hk_session_reset(sess);

  // Stage 3: Concurrent multi-session decode under same HkEngine (verifying thread-safety of shared dict/models)
  std::vector<std::thread> workers;
  for (int t = 0; t < 4; ++t) {
    workers.emplace_back([eng, &schemas, t]() {
      HkSession* s = hk_session_create(eng, schemas[t % schemas.size()].c_str());
      if (!s) return;
      hk_session_set_flags(s, HK_FLAG_PRIVATE_MODE | HK_FLAG_GRAMMAR,
                           HK_FLAG_PRIVATE_MODE | HK_FLAG_GRAMMAR);
      for (int iter = 0; iter < 50; ++iter) {
        const char* w = (iter % 2 == 0) ? "nikonkonjinkinthojiupuingak" : "hellowordgithub";
        for (const char* p = w; *p; ++p) {
          hk_session_key_event(s, static_cast<uint32_t>(*p), 0);
          (void)hk_session_snapshot(s, 16);
        }
        hk_session_select_candidate(s, 0);
        hk_session_editor_boundary(s);
        hk_session_reset(s);
      }
      hk_session_destroy(s);
    });
  }
  for (auto& th : workers) th.join();

  const size_t rss_end = ReadVmRssKb();
  const size_t fd_end = CountOpenFds();
  const double p50 = Percentile(key_ms, 50.0);
  const double p95 = Percentile(key_ms, 95.0);
  const double p99 = Percentile(key_ms, 99.0);
  const double pmax = Percentile(key_ms, 100.0);
  const long rss_delta_kb = static_cast<long>(rss_end) - static_cast<long>(rss_start);
  const long fd_delta = static_cast<long>(fd_end) - static_cast<long>(fd_start);

  printf("[ibus-stress] keys=%zu  P50=%.2fms  P95=%.2fms  P99=%.2fms  Max=%.2fms\n",
         key_ms.size(), p50, p95, p99, pmax);
  printf("[ibus-stress] RSS: %zu KB -> %zu KB (delta %+ld KB), FDs: %zu -> %zu (delta %+ld)\n",
         rss_start, rss_end, rss_delta_kb, fd_start, fd_end, fd_delta);

  hk_session_destroy(sess);
  hk_engine_destroy(eng);

  if (rss_delta_kb > 64 * 1024) {
    fprintf(stderr, "FAIL: RSS grew by %ld KB (> 64 MB)\n", rss_delta_kb);
    return 3;
  }
  if (fd_delta > 8) {
    fprintf(stderr, "FAIL: FD leak detected (%+ld FDs)\n", fd_delta);
    return 4;
  }
  if (p99 > 40.0) {
    fprintf(stderr, "FAIL: P99 key latency %.2fms exceeded 40ms gate\n", p99);
    return 5;
  }
  printf("[ibus-stress] PASS\n");
  return 0;
}
