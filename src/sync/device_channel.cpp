#include "device_channel.hpp"
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Storage.Streams.h>
#include "sync/sync_config.hpp"

namespace FaceRuntime::Sync
{
    using namespace winrt::Windows::Networking::Sockets;
    using winrt::Windows::Foundation::AsyncStatus;
    using winrt::Windows::Foundation::Uri;
    using winrt::Windows::Storage::Streams::DataWriter;
    using winrt::Windows::Storage::Streams::UnicodeEncoding;

    namespace
    {
        // http://host/... -> ws://host/... ; https:// -> wss:// (WebSocket di atas TLS)
        std::wstring ToWebSocketUrl(std::wstring const &serverUrl)
        {
            if (serverUrl.rfind(L"https://", 0) == 0)
                return L"wss://" + serverUrl.substr(8);
            if (serverUrl.rfind(L"http://", 0) == 0)
                return L"ws://" + serverUrl.substr(7);
            return serverUrl;
        }
    }

    DeviceChannel::DeviceChannel(DeviceConfig const &config)
        : url_(ToWebSocketUrl(config.serverUrl) + Routes::Channel), token_(config.token)
    {
    }

    DeviceChannel::~DeviceChannel()
    {
        close();
    }

    bool DeviceChannel::connect(std::chrono::seconds timeout)
    {
        close();
        try
        {
            // Objek socket baru tiap sambungan: MessageWebSocket tidak bisa dipakai ulang setelah tertutup.
            socket_ = MessageWebSocket();
            socket_.Control().MessageType(SocketMessageType::Utf8);
            socket_.SetRequestHeader(L"Authorization", L"Bearer " + token_);

            // Dipanggil Windows setiap ada pesan masuk. Cukup catat; kerja sebenarnya di thread agen.
            receivedRevoker_ = socket_.MessageReceived(winrt::auto_revoke, [this](MessageWebSocket const &, MessageWebSocketMessageReceivedEventArgs const &args)
                                                       {
                try
                {
                    auto reader = args.GetDataReader();
                    reader.UnicodeEncoding(UnicodeEncoding::Utf8);
                    const auto text = reader.ReadString(reader.UnconsumedBufferLength());
                    winrt::Windows::Data::Json::JsonObject message;
                    if (winrt::Windows::Data::Json::JsonObject::TryParse(text, message) &&
                        message.GetNamedString(L"type", L"") == L"reconcile")
                    {
                        reconcile_ = true;
                    }
                    // status_ack tidak perlu ditindaklanjuti: cukup bukti kanal hidup.
                }
                catch (winrt::hresult_error const &)
                {
                    open_ = false; // GetDataReader melempar bila sambungan putus saat pesan dibaca
                } });
            closedRevoker_ = socket_.Closed(winrt::auto_revoke, [this](IWebSocket const &, WebSocketClosedEventArgs const &)
                                            { open_ = false; });

            auto operation = socket_.ConnectAsync(Uri(url_));
            if (operation.wait_for(timeout) != AsyncStatus::Completed)
            {
                operation.Cancel();
                close();
                return false;
            }
            operation.GetResults(); // melempar bila gagal (server mati, 401, dsb.)
            open_ = true;
            return true;
        }
        catch (winrt::hresult_error const &)
        {
            close();
            return false;
        }
    }

    bool DeviceChannel::send(std::string const &text)
    {
        if (!open_)
        {
            return false;
        }
        try
        {
            DataWriter writer(socket_.OutputStream());
            writer.UnicodeEncoding(UnicodeEncoding::Utf8);
            writer.WriteString(winrt::to_hstring(text));
            writer.StoreAsync().get();
            writer.DetachStream(); // stream milik socket, jangan ikut ditutup bersama writer
            return true;
        }
        catch (winrt::hresult_error const &)
        {
            open_ = false;
            return false;
        }
    }

    void DeviceChannel::close()
    {
        open_ = false;
        receivedRevoker_.revoke();
        closedRevoker_.revoke();
        if (socket_)
        {
            try
            {
                socket_.Close(1000, L"bye"); // 1000 = penutupan normal
            }
            catch (winrt::hresult_error const &)
            {
            }
            socket_ = nullptr;
        }
    }
}
