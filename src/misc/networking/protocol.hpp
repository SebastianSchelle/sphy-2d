#ifndef PROTOCOL_HPP
#define PROTOCOL_HPP

#include <net-shared.hpp>
#include <std-inc.hpp>

#define CMD_FLAG_RESP 0x01
// Object pools: all objects of the sector in the visible area are sent with
// this time, missing ones do not exist anymore
#define CMD_FLAG_SNAPSHOT 0x02
// Object pools: last samples of destroyed objects
#define CMD_FLAG_DESTROYED 0x04

#define CMDAT_PREP(sType, cmd, flags)                                          \
    net::CmdQueueData cmdData;                                                 \
    cmdData.sendType = sType;                                                  \
    bitsery::Serializer<OutputAdapter> cmdser(OutputAdapter(cmdData.data));    \
    cmdser.value2b((uint16_t)cmd);                                             \
    cmdser.value1b((uint8_t)flags);                                            \
    cmdser.adapter().currentWritePos(prot::kCommandHeaderSize);
#define CMDAT_FIN()                                                            \
    cmdser.adapter().currentWritePos(3);                                       \
    cmdser.value4b((uint32_t)(cmdser.adapter().writtenBytesCount()             \
                              - prot::kCommandHeaderSize));                    \
    cmdData.data.resize(cmdser.adapter().writtenBytesCount());
#define CMDAT_FIN_REM_TAIL_BYTES(removeTailBytes)                              \
    cmdser.adapter().currentWritePos(3);                                       \
    cmdser.value4b((uint32_t)(cmdser.adapter().writtenBytesCount()             \
                              - prot::kCommandHeaderSize                       \
                              - (removeTailBytes)));                           \
    cmdData.data.resize(cmdser.adapter().writtenBytesCount()                   \
                        - (removeTailBytes));

#define CMDAT_PREP_TOKEN(sType, cmd, flags)                                    \
    net::CmdQueueData cmdData;                                                 \
    cmdData.sendType = sType;                                                  \
    bitsery::Serializer<OutputAdapter> cmdser(OutputAdapter(cmdData.data));    \
    cmdser.adapter().currentWritePos(prot::kUdpTokenPrefixBytes);              \
    cmdser.value2b((uint16_t)cmd);                                             \
    cmdser.value1b((uint8_t)flags);                                            \
    cmdser.adapter().currentWritePos(prot::kUdpPayloadOffset);
#define CMDAT_FIN_TOKEN()                                                      \
    cmdser.adapter().currentWritePos(prot::kUdpCommandHeaderOffset + 3);       \
    cmdser.value4b((uint32_t)(cmdser.adapter().writtenBytesCount()             \
                              - prot::kUdpPayloadOffset));                     \
    cmdData.data.resize(cmdser.adapter().writtenBytesCount());


namespace prot
{

// cmd(2) + flags(1) + payload-length(4)
inline constexpr std::size_t kCommandHeaderSize = 7;
inline constexpr std::size_t kPayloadLengthFieldBytes = 4;
inline constexpr std::size_t kUdpTokenPrefixBytes = 17;
inline constexpr std::size_t kUdpCommandHeaderOffset = kUdpTokenPrefixBytes;
inline constexpr std::size_t kUdpPayloadOffset =
    kUdpCommandHeaderOffset + kCommandHeaderSize;
inline constexpr uint32_t kMaxCommandPayloadBytes = 16u * 1024u * 1024u;

inline constexpr std::size_t kMaxSerializedChunkBytes = 1000;

typedef std::function<bool(bitsery::Serializer<OutputAdapter>&)>
    CmdContentWriter;

void writeMessageUdp(ConcurrentQueue<net::CmdQueueData>& sendQueue,
                     const udp::endpoint* endpoint,
                     CmdContentWriter contentWriter,
                     bool useToken = false,
                     uint16_t removeTrailingBytes = 0);
void writeMessageTcp(ConcurrentQueue<net::CmdQueueData>& sendQueue,
                     net::TcpConnection* tcpConnection,
                     CmdContentWriter contentWriter);
bool writeMessage(net::CmdQueueData& cmdData,
                  CmdContentWriter contentWriter,
                  bool useToken = false,
                  uint16_t removeTrailingBytes = 0);
bool writeCommand(bitsery::Serializer<OutputAdapter>& cmdser,
                  uint16_t cmd,
                  uint8_t flags,
                  CmdContentWriter contentWriter);

class MsgComposer
{
  public:
    static constexpr size_t HeaderSize = 7;
    MsgComposer(net::SendType type,
                const udp::endpoint& endpoint,
                bool useToken = true);
    MsgComposer(net::SendType type, net::TcpConnection* tcpConnection);
    ~MsgComposer();
    void resetData();
    void startCommand(uint16_t cmd, uint8_t flags);
    void execute(ConcurrentQueue<net::CmdQueueData>& sendQueue);
    void finishCommand();
    bool hasData() const
    {
        return hasContent;
    }
    bitsery::Serializer<OutputAdapter>* ser = nullptr;

  private:
    net::CmdQueueData cmdData;
    size_t currCmdPos = 0;
    size_t currLenPos = 0;
    bool hasContent = false;
    bool cmdFinished = true;
};

namespace cmd
{

enum class State
{
    SUCCESS,
    FAILURE,
};

struct MoveToFlags
{
    uint8_t queue : 1 = 0;
};

namespace Rtf
{
typedef uint16_t Flags;
constexpr Flags None = 0;
constexpr Flags HasTransform = 1;
constexpr Flags HasTurret = 2;
constexpr Flags HasThrust = 4;
}  // namespace Rtf

#define OPOOL_IDS(name, addr)                                                  \
    const uint16_t SEND_BEGIN_##name = (addr);                                 \
    const uint16_t SEND_DATA_##name = (addr) + 1;                              \
    const uint16_t SEND_END_##name = (addr) + 2;

const uint16_t LOG = 0x0001;
const uint16_t TIME_SYNC = 0x0002;
const uint16_t AUTHENTICATE = 0x0003;
const uint16_t WORLD_INFO = 0x0004;
const uint16_t CONSOLE_CMD = 0x0005;
const uint16_t VERSION_CHECK = 0x0006;
const uint16_t SLOW_DUMP = 0x0007;
const uint16_t REQ_ALL_COMPONENTS = 0x0008;
const uint16_t SEL_CMD_MOVETO = 0x0009;
const uint16_t NOTIFY_CLIENT_READY = 0x000A;
const uint16_t SEL_CMD_COLLECT = 0x000B;
const uint16_t ACTIVE_ENTITY_SWITCHED = 0x000C;
const uint16_t ALL_ENTT_COMPONENTS = 0x000D;
const uint16_t ACTIVE_SECTOR_UPDATE = 0x000E;
const uint16_t THIRD_PERSON_CTRL = 0x000F;
const uint16_t CLIENT_INFO = 0x0010;
const uint16_t TOTAL_NUM_ENTITIES = 0x0011;
const uint16_t DESTROY_ENTITY = 0x0012;
const uint16_t ACK_WORKSEQUENCER = 0x0013;
const uint16_t CLIENT_VIEW_RECT = 0x0014;
const uint16_t UPD_ECS_REALTIME = 0x0015;
const uint16_t REALTIME_DATA_ACT_ENT = 0x0016;
const uint16_t UPD_ECS_MAP = 0x0017;
const uint16_t UPD_GEN_INFO = 0x0018;
const uint16_t HANDSHAKE = 0x0019;
const uint16_t SHUTDOWN = 0x0020;
const uint16_t GAME_EVENTS = 0x0021;  // see game-event.hpp
const uint16_t SEL_CMD_FOLLOW = 0x0022;
const uint16_t SEL_CMD_ATTACK = 0x0023;
const uint16_t CONTROL_RELEASED = 0x0024;  // see def::ThirdPersonControl
// see task-path.hpp
const uint16_t SUB_TASK_PATHS = 0x0025;
const uint16_t UPD_TASK_PATHS = 0x0026;
// see ship-details.hpp
const uint16_t SUB_SHIP_DETAILS = 0x0027;
const uint16_t UPD_SHIP_DETAILS = 0x0028;
const uint16_t SEL_CMD_EJECT = 0x0029;
const uint16_t SEL_CMD_DEFAULT_TASK = 0x002A;
const uint16_t SEL_CMD_TURRET_ASSIGN = 0x002B;   // turret to a group
const uint16_t SEL_CMD_TURRET_GROUP = 0x002C;    // settings of a group
const uint16_t SEL_CMD_MINE = 0x002D;            // as SEL_CMD_ATTACK
const uint16_t SEL_CMD_COLLECT_FILTER = 0x002E;  // ship, ecs::CollectFilter
const uint16_t SEL_CMD_SALVAGE = 0x0030;         // as SEL_CMD_ATTACK
const uint16_t SEL_CMD_COMBAT = 0x002F;          // ship, ecs::Combat
const uint16_t SEL_CMD_RESUPPLY = 0x0032;        // as SEL_CMD_ATTACK
// ship, def::DroneType, def::DroneBehaviour
const uint16_t SEL_CMD_DRONES = 0x0033;


const uint16_t SEND_DATA_PROJ = 0x1000;
const uint16_t SEND_DATA_ITEM = 0x1001;
const uint16_t SEND_DATA_BEAM = 0x1002;
const uint16_t SEND_DATA_DRONE = 0x1003;
// Flags of SEND_DATA_DRONE, see opool::Drone
const uint8_t DRONE_FLAG_BELOW = 0x01;
const uint8_t DRONE_FLAG_WELDS = 0x02;

// see debug-draw.hpp
const uint16_t DBG_SUBSCRIBE = 0x4000;
const uint16_t DBG_DRAW = 0x4001;

}  // namespace cmd

}  // namespace prot

#endif
