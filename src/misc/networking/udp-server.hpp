#ifndef UDP_SERVER_HPP
#define UDP_SERVER_HPP

#include <net-shared.hpp>
#include <std-inc.hpp>

namespace net
{

static const size_t UDP_REC_BUF_LEN = 1024;

class UdpServer
{
  public:
    UdpServer(boost::asio::io_context& io_context,
              int port,
              ReceiveCallback receiveCallback);
    /** Only call on the thread running the io_context */
    void close();
    void sendMessage(udp::endpoint endpoint, const std::vector<uint8_t>& data);

  private:
    void startReceive();

    void handleReceive(const boost::system::error_code& error,
                       size_t bytes_received);

    udp::socket socket_;
    udp::endpoint remote_endpoint_;
    char recvBuf[UDP_REC_BUF_LEN];
    ReceiveCallback receiveCallback;
    std::atomic<bool> running{true};
};

}  // namespace net

#endif