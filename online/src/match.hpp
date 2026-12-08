// Match flow ported, without Qt, from YouGame's own Dolphin plugin code (YouGameMatch, which YouGame
// wrote; MIT here like the rest of this library).
#pragma once
#include <map>
#include <mutex>
#include <set>
#include "rooms.hpp"

namespace ygonline {
struct MatchLinkCalls {
  void* ctx = nullptr;
  void (*send)(void*, const void*, size_t) = nullptr;
  size_t (*read)(void*, uint8_t*, uint32_t) = nullptr;
  void (*done)(void*) = nullptr;
};
class MatchChannel {
public:
  enum State { Connecting, Up, Closed };
  virtual ~MatchChannel() = default;
  static std::shared_ptr<MatchChannel> open(const json::Value& handles);
  virtual State state(uint16_t id) const = 0;
  virtual void send(uint16_t id, const void*, size_t) = 0;
  virtual size_t read(uint16_t id, uint8_t*, uint32_t) = 0;
};
struct MatchConfig {
  std::string slug, version, pool, fingerprint, profile, dataDir;
  bool staging = false;
  int seats = 1;
  // modes[]'s {id, pool} pairs, as a build declares them in yougame-native.json (and a listing in pool_modes).
  std::vector<std::pair<std::string, std::string>> modePools;
  static MatchConfig read(const std::string& json, MatchConfig defaults);
  // The pool a search for `target` joins: the target's own pool, else its mode's (`mode`, default unranked) entry
  // in modes[], else the top-level pool.
  std::string poolFor(const std::string& target) const;
};
// State and requests live on Loop. Snapshot methods take a mutex; frame/driver calls
// never wait for HTTP, sign-in, an app reply or a socket. Send must deliver answers asynchronously.
class Match {
public:
  using Send = std::function<bool(const std::string&)>;
  using Channel = std::function<std::shared_ptr<MatchChannel>(const json::Value&)>;
  Match(Loop&, Platform&, MatchConfig, Send, Channel = MatchChannel::open);
  ~Match();
  void configure(MatchConfig defaults) { config_ = std::move(defaults); } // loop thread, before find
  void resetSnapshot(); // calling thread, before posting find/cancel
  bool requested(int64_t id) const { return pending_.count(id) != 0; } // loop thread
  void find(const std::string& mode, const std::string& target);
  void cancel();
  void over();
  void receipt(const std::string& bytes);
  void tick();
  void disconnected();
  // True: a private answer or connection event. Other pushes may still matter to this flow.
  bool line(const std::string&);
  int take(void* out, size_t cap);
  int status(char* out, size_t cap) const;
  int link(void* out);
  // Version 2: status changes, or the link and ticket together (1 status, 2 ready, 3 failed, 0 none).
  int next(std::string& phase, std::string& text, void* link, std::string& ticket, size_t max);
private:
  friend struct MatchTest;
  using V = json::Value;
  struct Pending { std::string type; int64_t until; uint64_t generation; std::function<void(const V&)> done; bool always = false; };  // always: answered even after a cancel
  struct Link;
  void ask(const std::string&, const std::string&, std::function<void(const V&)> = {}, int64_t timeout = 30000);
  void hello();
  void begin();
  void ticket(bool renew = false);
  void seat();
  void connect(const std::string& room);
  void frame(const V&, bool held = false);
  void players(const V&);
  void peer(const V&);
  void send(int64_t conn, const std::string&);
  void peerSend(const std::string&, const std::string& = "");
  void sendCode();
  void openLink();
  void settle(bool);
  void start();
  void endRoom();
  void closeConn(int64_t&);
  void closeHeld();
  void closeLink();
  void failMatch(const std::string&, bool ours = false);
  void searchAgain();
  void rejoin();
  void fail(const std::string&);
  void sweepReceipts(bool ending);
  void show(const std::string& phase, const std::string& text, const std::string& error = "");
  std::string ticketBytes() const;
  Loop& loop_; Platform& platform_; MatchConfig config_, active_; Send write_; Channel channelOpen_;
  std::map<int64_t, Pending> pending_;
  std::set<int64_t> connections_, linkIds_;
  int64_t next_ = 0x100000000LL;
  uint64_t generation_ = 0, linkRun_ = 0;
  std::string phase_ = "idle", mode_, target_, request_, requestType_ = "mpTicket", searchText_;
  V ticket_, hello_;
  bool finding_ = false, signing_ = false, broker_ = false, links_ = false, withoutApp_ = true;
  bool opted_ = false, ready_ = false, requeue_ = false, opening_ = false, askingSeat_ = false;
  int helloTries_ = 0, player_ = -1;
  int64_t helloAt_ = 0, conn_ = 0, held_ = 0, ticketAt_ = 0, roomAt_ = 0, goAt_ = 0;
  int64_t pingAt_ = 0, heldPingAt_ = 0, requeueAt_ = 0, linkAt_ = 0, droppedAt_ = 0, rejoinAt_ = 0;
  std::string room_, friendRoom_, me_, peer_, secret_, proposal_, myLink_, peerLink_, connError_;
  std::string equiv_; // OMC_EQUIV: the site's signed equivalence group for this match, "" = none
  bool framed_=false;  // a queue matched/go frame named this room: its equiv (or none) is the only one
  std::string sessionSeed_, identity_, voucher_, playerName_;
  std::shared_ptr<MatchChannel> channel_;
  std::string channelHandles_;
  std::shared_ptr<Link> current_;
  std::weak_ptr<Link> given_;
  mutable std::mutex snapshot_;
  std::string status_ = "{\"phase\":\"idle\",\"text\":\"\"}", output_;
  bool failed_ = false, handed_ = false, receiptSeen_ = false, taken_ = false;
  std::string text_;          // snapshot: the status text as shown
  uint64_t shown_ = 0, seen_ = 0;  // snapshot: show() count, and the count next() last reported
  int64_t sweepAt_ = 0;
  std::set<std::string> sending_;   // receipt files with an upload in flight
  std::map<std::string, int> refused_;  // receipt files YouGame turned down, and how often
  std::set<std::string> before_;  // receipt files already there when this match started
};
std::string matchHex(const std::string&);
std::string matchJoinCode(const std::string& secret10);
std::string matchCodeSecret(const std::string& code); // the 10-byte secret, or empty
} // namespace ygonline
