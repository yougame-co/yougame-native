// Match flow ported, without Qt, from YouGame's own Dolphin plugin code (YouGameMatch, which YouGame
// wrote; MIT here like the rest of this library).
#pragma once
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <utility>
#include <vector>
#include "rooms.hpp"

struct omc_room_relay; // third_party/omc: libomc's room relay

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
  // The direct ring is shared. Reading one link at a time would discard siblings.
  virtual size_t readAny(uint16_t&, uint8_t*) { return 0; }
};
struct MatchConfig {
  std::string slug, version, pool, fingerprint, profile, dataDir, copyBuild;
  std::optional<std::string> engineRelease; // absent = unknown, present but empty = invalid
  bool staging = false;
  bool agentTest = false;  // YOUGAME_AGENT_TEST=1 (agent_test.hpp): never online unless staging; not read from JSON
  enum class PeerFault { None, Drop, Silent };
  PeerFault peerFault = PeerFault::None; // agent environment only, never read from game options
  // "guest": true, in yougame-native.json or a queue or room Find: join the shared pool or a private room with no YouGame
  // account (POST /api/omc/queue), signed by the Find's session key. Needs omc_fingerprint and a profile.
  bool guest = false;
  int seats = 1;
  struct Mode {
    std::string id, pool;
    int players, minPlayers, seatsPerComputer;
  };
  std::vector<Mode> modes;
  // Resolved for each Find. Keep the declaration intact for the next search.
  Mode selected{};
  // Set only by the engine's opt-in call, never by a room or Find JSON.
  std::string issuerName, issuerKey;
  uint8_t maxMinor = 0;
  bool namedMesh() const { return selected.pool.rfind("omc-1:",0)==0; }
  bool omc1() const {
    return !modes.empty() && issuerKey.size()==32 && (namedMesh() ||
           (selected.players>2 && selected.pool.rfind("omc-0:",0)!=0));
  }
  static MatchConfig read(const std::string& json, MatchConfig defaults);
  const char* validationError() const;
  std::string roomTarget(const json::Value& invite) const;
};
class OmcSession;
// An admitted joint-pool Find. Only the public key crosses the pool ABI.
struct PoolFind {
  std::shared_ptr<const OmcSession> session;
  std::string ticket, game, pool, mode, profile, fingerprint, channel, build;
  std::optional<std::string> engineRelease;
  bool guest;
  int64_t issued;
  bool localFallback = false;
  bool app = false; // admitted by the YouGame app (stdio relay or its local channel), not this process
};
// State and requests live on Loop. Snapshot methods take a mutex; frame/driver calls
// never wait for HTTP, sign-in, an app reply or a socket. Send must deliver answers asynchronously.
class Match {
public:
  using Send = std::function<bool(const std::string&)>;
  Send localSend; // the in-process broker, even after switching out of a guest search
  using Channel = std::function<std::shared_ptr<MatchChannel>(const json::Value&)>;
  Match(Loop&, Platform&, MatchConfig, Send, Channel = MatchChannel::open);
  ~Match();
  void configure(MatchConfig defaults) { config_ = std::move(defaults); } // loop thread, before find
  int pairKey(char* out);
  uint64_t resetSnapshot(bool newFind = false, bool paired = false); // calling thread, before posting find/cancel
  void leavingRoom() { std::lock_guard lock(snapshot_); openRoom_.clear(); } // calling thread, before posting over
  bool sameRoom(const std::string& mode, const std::string& target) const; // calling thread: already in that room
  std::shared_ptr<const PoolFind> poolFind() const {
    std::lock_guard lock(snapshot_);
    return poolFind_;
  }
  bool claimHelloRoom() { if (joinedHello_) return false; joinedHello_=true; return true; }
  bool requestedHello(int64_t id) const {
    const auto it=pending_.find(id);
    return it!=pending_.end() && it->second.generation==generation_ && it->second.type=="hello";
  } // loop thread
  bool guest() const { return active_.guest && (mode_=="queue" || mode_=="room"); }
  int64_t playing() const { return withoutApp_ && !guest() && phase_=="matched" ? conn_ : 0; }
  bool localBroker() const { return guest() || localAccount_; }
  void find(const std::string& mode, const std::string& target);
  void find(const std::string& mode, const std::string& target, MatchConfig active, uint64_t request = 0);
  void cancel();
  void leave(bool cancelSearch); // explicit game action, distinct from a driver or socket ending
  int setReport(const char* id, const int* games, size_t count);
  int setAbort(const char* id);
  // The dual queue (yougame_online.h hold): pause or resume this queue's ticket.
  void hold(bool paused);
  void over(bool closing = false);
  bool finishLink(bool closing = false); // also checked at close, before discarding a driver's done()
  bool reportingRoom() const { return hosted_ && hosted_->reportUntil; } // loop thread
  std::function<void(const std::string&)> onResult;
  std::function<void()> onOver;
  void receipt(const std::string& bytes);
  void tick();
  // True: a private answer or connection event. Other pushes may still matter to this flow.
  enum class Broker { Current, App, Local };
  void disconnected(Broker source = Broker::App);
  bool line(const std::string&, Broker source = Broker::Current);
  int take(void* out, size_t cap);
  int status(char* out, size_t cap) const;
  int link(void* out);
  int takeMesh(void* config, void* callbacks, unsigned char* minor);
  // Version 2: status changes, or the link and ticket together (1 status, 2 ready, 3 failed, 0 none).
  int next(std::string& phase, std::string& text, void* link, std::string& ticket, size_t max);
private:
  friend struct MatchTest;
  using V = json::Value;
  struct Pending { std::string type; int64_t until; uint64_t generation; std::function<void(const V&)> done; bool always = false, local = false; };  // always: answered even after a cancel
  struct Link;
  int64_t ask(const std::string&, const std::string&, std::function<void(const V&)> = {}, int64_t timeout = 30000, bool local = false);
  void hello();
  void compareAppAccount(const std::string&,const std::string&);
  bool chooseAccount(const json::Value&);
  bool guestRequest();
  bool guestRoom() const { return mode_=="room" && guest(); }
  void roomRefused(const V&);
  void roomEnded(const std::string& text, const std::string& code);
  // roomGone_: this seat's room is over, so nothing rejoins it; a match on its own link plays on.
  bool roomGone_ = false, roomClosed_ = false;
  std::string lastRoom_; // the code this game just played in, while its host may be on the way back
  int64_t lastRoomAt_ = 0;
  int rematchTries_ = -1; // -1: not a rematch by the same code
  int busyRetries_ = 0, busySeconds_ = 0;
  int64_t busyAt_ = 0, waitUntil_ = 0;
  bool directSearch_ = false;
  bool waitingExpired();
  void showRoomCodes(const V&);
  bool automatic_ = false, allowGuest_ = false, localAccount_ = false, mismatchLogged_ = false;
  void readPlayer(const V& hello);
  void forgetPlayer();
  std::string accountName() const;
  bool nameHidden_ = false; // the last hello said this game may not have the player's name
  void begin();
  void ticket(bool renew = false);
  bool canProveSeat() const;
  void seat(bool openQueue = false);
  void portSeats();
  void updateSeatRequest();
  bool guestSeats(const V&);
  struct Delegation {
    std::string player, signature, voucher; // raw bytes
    uint64_t expiry = 0;
    bool verified(const std::string& profile, const std::string& pub, uint8_t index) const;
  };
  std::vector<Delegation> localSeats_;
  int64_t guestSkew_ = 0; // seconds ahead of the local clock for this Find
  void findKey(bool paired = false);
  void connect(const std::string& room);
  void frame(const V&, bool held = false);
  void players(const V&);
  // Only Loop changes the lifetime of the set. The game copies its decision
  // under snapshot_. Signing, sending and the bounded wait all run on Loop.
  struct Set {
    std::string id, info, games;
    int bestOf, wins;
    int64_t expires;
    bool abort=false, sent=false, final=false;
  };
  std::optional<Set> set_;
  std::string setResult_;
  int64_t setUntil_=0, welcomeUntil_=0;
  bool setWelcomed_=false;
  std::function<void()> afterSet_;
  bool rankedSet() const {
    return guest() && mode_=="queue" && active_.selected.id=="bo3" && active_.selected.pool=="omc-0:pplus-bo3";
  }
  bool beginSet(const V&);
  void setResult(const V&);
  bool flushSet(bool leaving=false);
  struct Mesh;
  std::shared_ptr<Mesh> mesh_, readyMesh_;
  std::string offerDigest_, offerRoster_, offerPolicy_, roomRelay_;
  std::vector<std::string> offerPeers_;
  V roomPlayers_;
  bool meshOffer(const V&);
  std::string acceptIdentity(const std::string& id, const std::string& mode, bool roomVote) const;
  std::string acceptFrame(const std::string& id, const std::string& mode) const;
  bool meshCommit(const V&);
  // Only the hosted Rooms protocol has a lobby revision and an in-room verdict.
  struct Hosted {
    std::string compatibility, claim, encoded, matchId, teams;
    std::string pending, superseded; // Rooms serializes admission commands and replies by action.
    std::vector<std::string> seats, playerKeys;
    int64_t revision=-1, reportUntil=0;
    uint64_t deadline=0;
    bool committed=false, retired=false;
  };
  std::optional<Hosted> hosted_;
  bool hostedFrame(const V&, const std::string& kind);
  bool hostedLobby(const V&);
  bool hostedOffer(const V&);
  bool hostedReceipt(const std::string&);
  void hostedReport(const std::string& receipt, const char* reason);
  void meshFrame(const V&, const std::string&);
  void meshOpen();
  void meshTick();
  void meshAbort(bool admission);
  void meshEnd();
  bool meshDone(bool closing);
  bool meshClosed(int64_t id);
  void preparing(const V&);
  void stopPreparing(bool show);
  void peer(const V&);
  void send(int64_t conn, const std::string&);
  void peerSend(const std::string&, const std::string& = "");
  void sendCode();
  void openLink();
  void settle(bool);
  void start();
  bool withdrawPlacement();
  void endRoom();
  void closeConn(int64_t&);
  void closeSocket(int64_t id, bool local);
  void closeHeld();
  void closeLink();
  void closeDirect(int64_t id, bool local);
  void tellMatchFailed(const std::string& text, const char* reason);
  void failMatch(const std::string&, bool ours = false, const char* reason = nullptr);
  void searchAgain();
  void searchExpired();
  void rejoin();
  void fail(const std::string&, const char* reason = nullptr, std::string code = "other");
  void failAnswer(const std::string& type,const V& answer); // a refused request: its words, code and wait
  std::string refusal(const std::string& type,const V& answer); // words(answer); logs a request the app doesn't know
  void sweepReceipts(bool ending);
  void show(const std::string& phase, const std::string& text, const std::string& error = "", const std::string& code = "other", bool opened = false);
  std::string matchEquiv(const V* go = nullptr) const;
  std::string ticketBytes() const;
  Loop& loop_; Platform& platform_; MatchConfig config_, active_; Send write_; Channel channelOpen_;
  std::map<int64_t, Pending> pending_;
  std::set<int64_t> connections_, linkIds_;
  int64_t next_ = 0x100000000LL;
  uint64_t generation_ = 0, linkRun_ = 0;
  std::string phase_ = "idle", mode_, target_, request_, requestType_ = "mpTicket", searchText_;
  V ticket_;
  bool finding_ = false, signing_ = false, broker_ = false, links_ = false, withoutApp_ = true;
  bool paused_ = false, joinedHello_ = false;
  int64_t resumeUntil_ = 0;
  std::optional<V> waitingProposal_; // the held queue can propose again while seat zero is refreshed
  std::string accepted_; // accepted proposal, until go or its cancellation
  int64_t seatRequest_ = 0; // outstanding OMC0 playerSeat request
  bool ready_ = false, requeue_ = false, opening_ = false;
  int helloTries_ = 0, player_ = -1;
  int64_t accountUntil_ = 0, accountRetry_ = 0;
  int64_t helloAt_ = 0, conn_ = 0, held_ = 0, ticketAt_ = 0, roomAt_ = 0, goAt_ = 0;
  // An invited friend still getting the build (the app's roomPreparing push): the room waits for them. At = their
  // last word (it counts for 60 s), since = their first (15 min at most). 0 = nobody preparing.
  int64_t preparingAt_ = 0, preparingSince_ = 0;
  int64_t pingAt_ = 0, heldPingAt_ = 0, requeueAt_ = 0, linkAt_ = 0, droppedAt_ = 0, rejoinAt_ = 0;
  int rejoinDelay_ = 0;
  std::string room_, friendRoom_, me_, peer_, secret_, proposal_, myLink_, peerLink_, connError_, connErrorCode_;
  std::string signedTicket_; // raw placement bytes, independent of room access and its renewals
  std::string equiv_; // OMC_EQUIV: the site's signed equivalence group for this match, "" = none
  bool framed_=false;  // a queue matched/go frame named this room: its equiv (or none) is the only one
  std::string sessionSeed_, identity_, voucher_;
  std::string playerName_, playerId_, playerScope_;
  std::string peerName_; // the room's name for the opponent: the matched status's "opponent"
  std::string opponent_;  // peerName_ as the match started, under snapshot_: take() runs on the game's thread
  std::string nextPairSeed_, submittedPairSeed_; // under snapshot_: reserved, then bound to requestedFind_
  std::string findSeed_; // a queue Find's session key seed: its public key went on the ticket (omc_session), so the seat signs with it
  std::shared_ptr<MatchChannel> channel_;
  std::string channelHandles_;
  std::shared_ptr<Link> current_;
  std::weak_ptr<void> given_;
  mutable std::mutex snapshot_;
  void clearSnapshot(bool newFind); // snapshot_ held
  uint64_t requestedFind_ = 0, runningFind_ = 0;
  std::string roomStatus_, openAlias_; // the site-confirmed long and short codes, under snapshot_
  std::string openRoom_; // friendRoom_ in lower case, for the calling thread (snapshot_ held)
  std::string matchedStatus(const char* error = nullptr) const;
  bool matchedGuestRoom_ = false;
  std::shared_ptr<const PoolFind> poolFind_;
  std::string status_ = "{\"phase\":\"idle\",\"text\":\"\",\"queued\":false}", output_;
  int retryAfter_ = 0; // seconds the site asked for, only while its refusal is being shown
  bool roomCarries_ = false; // this room's welcome offered its own relay
  bool queued_ = false; // protected by snapshot_, true only after the queue socket opens
  bool failed_ = false, handed_ = false, receiptSeen_ = false, taken_ = false;
  std::string shownPhase_ = "idle", text_; // snapshot includes proposed while the socket remains in queue
  uint64_t shown_ = 0, seen_ = 0;  // snapshot: show() count, and the count next() last reported
  int64_t sweepAt_ = 0;
  std::set<std::string> sending_;   // receipt files with an upload in flight
  std::map<std::string, int64_t> retryAt_; // next file sweep allowed by the host
  std::map<std::string, int> refused_;  // receipt files YouGame turned down, and how often
  std::set<std::string> before_;  // receipt files already there when this match started
  // libomc's room relay: when the direct link fails, the match's packets go over the room's socket.
  omc_room_relay* rr_ = nullptr;
  bool peerSilent_ = false;  // the other copy never sent its LINK answer
  std::string linkClose_;    // how our direct link closed (the app's close code), for the relay's why
};
std::string matchHex(const std::string&);
std::string matchJoinCode(const std::string& secret10);
std::string matchCodeSecret(const std::string& code); // the 10-byte secret, or empty
} // namespace ygonline
