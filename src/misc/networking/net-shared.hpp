#ifndef NET_SHARED_HPP
#define NET_SHARED_HPP

#include <std-inc.hpp>

namespace net
{

class TcpConnection;

struct ConnectData
{
    std::string token = "1234abcd1234abcd";
    std::string ipAddress = "127.0.0.1";
    int udpPortServ = 29201;
    int tcpPortServ = 29200;
    int udpPortCli = 29202;
#ifdef SERVER
    udp::endpoint udpEndpoint;
    asio::ip::address address;
    TcpConnection* connection = nullptr;
#endif
};

const ConnectData ConnectDataMenu = ConnectData{.token = "1234abcd1234abcd",
                                                .ipAddress = "127.0.0.1",
                                                .udpPortServ = 29201,
                                                .tcpPortServ = 29200,
                                                .udpPortCli = 29202};

typedef std::function<
    void(udp::endpoint endpoint, const char* data, size_t length)>
    ReceiveCallback;
typedef std::function<void(const char* data, size_t length)> TcpReceiveCallback;

class TcpConnection;
typedef std::function<
    void(const char* data, size_t length, TcpConnection* connection)>
    ReceiveCallbackConn;
typedef std::function<void(TcpConnection* connection)> TcpDisconnectCallback;
typedef std::function<void()> ConnectionClosedCallback;

/**
 * An update of a large battle has hundreds of packets at once, which do not fit
 * in the default buffers. The system may limit the sizes.
 */
inline void setUdpBufferSizes(udp::socket& socket)
{
    constexpr int kBufferSize = 4 * 1024 * 1024;  // [bytes]
    boost::system::error_code ec;
    (void)socket.set_option(asio::socket_base::receive_buffer_size(kBufferSize),
                            ec);
    if (ec)
    {
        LG_W("UDP receive buffer not changed: {}", ec.message());
    }
    (void)socket.set_option(asio::socket_base::send_buffer_size(kBufferSize),
                            ec);
    if (ec)
    {
        LG_W("UDP send buffer not changed: {}", ec.message());
    }
}

enum class SendType
{
    UDP,
    TCP
};

struct CmdQueueData
{
    SendType sendType;
    udp::endpoint udpEndpoint;
    TcpConnection* tcpConnection = nullptr;
    std::vector<uint8_t> data;
    bool tcpDisconnected = false;
    uint32_t tcpDisconnectedHandleValue = 0;
};

typedef std::function<void(const net::CmdQueueData&)> TcpReceiveClb;

// EXT_SER(ClientInfo, s.text1b(o.token, 16); s.text1b(o.name, o.name.size());
//         s.value2b(o.portUdp);
//         s.text1b(o.address, o.address.size());)

struct TimeSync
{
    long t0;  // Client time at request sent
    long t1;  // Server time at request arrival
    long t2;  // Client time at response received
    uint8_t cnt = 0;
    bool waiting = false;
    bool synced = false;  // serverOffset and serverLatency are valid
    long latency[10];
    long offset[10];
    long serverOffset = 0;
    long serverLatency = 0;
};

enum class RcvCmdState
{
    ParseCmd0,
    ParseCmd1,
    ParseFlags,
    ParseLen0,
    ParseLen1,
    ParseLen2,
    ParseLen3,
    ParseData,
};


}  // namespace net

#endif