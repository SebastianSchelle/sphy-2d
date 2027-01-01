#include "udp-client.hpp"

namespace net
{

UdpClient::UdpClient(boost::asio::io_context& io_context,
                     int port,
                     udp::endpoint endpoint,
                     ReceiveCallback receiveCallback)
    : socket(io_context), devServerEndpoint(endpoint),
      receiveCallback(receiveCallback)
{
    socket.open(udp::v4());
    socket.set_option(boost::asio::socket_base::reuse_address(true));
    setUdpBufferSizes(socket);
    socket.bind(udp::endpoint(udp::v4(), port));
    running.store(true);
    startReceive();
}

void UdpClient::close()
{
    if (!running.exchange(false))
    {
        return;
    }
    LG_I("Shutting down Udp client");
    boost::system::error_code ec;
    [[maybe_unused]] const auto cancelled = socket.cancel(ec);
    [[maybe_unused]] const auto closed = socket.close(ec);
}

void UdpClient::sendMessage(const std::vector<uint8_t>& data)
{
    if (!running.load())
    {
        return;
    }
    // Has to exist until it is sent
    auto buffer = std::make_shared<std::vector<uint8_t>>(data);
    socket.async_send_to(
        boost::asio::buffer(*buffer),
        devServerEndpoint,
        [buffer](const boost::system::error_code& ec, std::size_t bytes)
        {
            if (ec)
            {
                LG_W("Send failed: {}", ec.message());
            }
        });
}

void UdpClient::sendMessageTo(udp::endpoint endpoint,
                              const std::vector<uint8_t> data)
{
    if (!running.load())
    {
        return;
    }
    socket.send_to(boost::asio::buffer(data), endpoint);
}

void UdpClient::startReceive()
{
    if (!running.load())
    {
        return;
    }
    socket.async_receive_from(
        boost::asio::buffer(recvBuf, UDP_REC_BUF_LEN),
        devServerEndpoint,
        [this](const boost::system::error_code& ec, std::size_t bytes)
        { handleReceive(ec, bytes); });
}

void UdpClient::handleReceive(const boost::system::error_code& error,
                              size_t bytes_received)
{
    if (!running.load())
    {
        return;
    }
    if (!error && bytes_received > 0)
    {
        if (receiveCallback)
        {
            receiveCallback(devServerEndpoint, recvBuf, bytes_received);
        }
        else
        {
            LG_D("Received: {}", std::string(recvBuf, bytes_received));
        }
        if (running.load())
        {
            startReceive();
        }
    }
    else if (error)
    {
        if (error == boost::asio::error::operation_aborted)
        {
            return;
        }
        else
        {
            // close();
            LG_E("UDP receive failed: {}", error.message());
        }
    }
}

}  // namespace net
