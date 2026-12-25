#include <windows.h>
#include <audioclient.h>
#include <propkey.h>
#include <functiondiscoverykeys_devpkey.h>
#include <mmdeviceapi.h>
#include <propvarutil.h>
#include <setupapi.h>
#include <usb.h>
#include <winusb.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "device_guid.h"

namespace {

using Microsoft::WRL::ComPtr;

struct HandleCloser {
    void operator()(void* handle) const noexcept {
        if (handle && handle != INVALID_HANDLE_VALUE) CloseHandle(handle);
    }
};
using UniqueHandle = std::unique_ptr<void, HandleCloser>;

struct WinUsbCloser {
    void operator()(void* handle) const noexcept {
        if (handle) WinUsb_Free(handle);
    }
};
using UniqueWinUsb = std::unique_ptr<void, WinUsbCloser>;

struct DevInfoCloser {
    void operator()(void* handle) const noexcept {
        if (handle && handle != INVALID_HANDLE_VALUE)
            SetupDiDestroyDeviceInfoList(static_cast<HDEVINFO>(handle));
    }
};
using UniqueDevInfo = std::unique_ptr<void, DevInfoCloser>;

struct IsochBufferCloser {
    void operator()(void* handle) const noexcept {
        if (handle) WinUsb_UnregisterIsochBuffer(handle);
    }
};
using UniqueIsochBuffer = std::unique_ptr<void, IsochBufferCloser>;

struct VirtualFreeCloser {
    void operator()(void* memory) const noexcept {
        if (memory) VirtualFree(memory, 0, MEM_RELEASE);
    }
};
using UniqueVirtualMemory = std::unique_ptr<void, VirtualFreeCloser>;

struct Device {
    std::wstring path;
    UniqueHandle file;
    UniqueWinUsb usb;
};

struct PipeChoice {
    UCHAR alternate = 0;
    WINUSB_PIPE_INFORMATION_EX pipe{};
};

std::wstring ErrorMessage(DWORD code) {
    wchar_t* raw = nullptr;
    const DWORD flags = FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                        FORMAT_MESSAGE_IGNORE_INSERTS;
    FormatMessageW(flags, nullptr, code, 0, reinterpret_cast<wchar_t*>(&raw), 0, nullptr);
    std::wstring message = raw ? raw : L"Erreur inconnue";
    if (raw) LocalFree(raw);
    while (!message.empty() && (message.back() == L'\r' || message.back() == L'\n'))
        message.pop_back();
    return message;
}

std::vector<std::wstring> EnumerateDevicePaths() {
    std::vector<std::wstring> paths;
    std::set<std::wstring> uniquePaths;
    for (const GUID& interfaceGuid : SONY_DCR_INTERFACE_GUIDS) {
        UniqueDevInfo info(SetupDiGetClassDevsW(&interfaceGuid, nullptr, nullptr,
                                                DIGCF_PRESENT | DIGCF_DEVICEINTERFACE));
        if (info.get() == INVALID_HANDLE_VALUE) continue;

        for (DWORD index = 0;; ++index) {
            SP_DEVICE_INTERFACE_DATA interfaceData{};
            interfaceData.cbSize = sizeof(interfaceData);
            if (!SetupDiEnumDeviceInterfaces(static_cast<HDEVINFO>(info.get()), nullptr,
                                             &interfaceGuid, index, &interfaceData)) {
                if (GetLastError() == ERROR_NO_MORE_ITEMS) break;
                continue;
            }

            DWORD required = 0;
            SetupDiGetDeviceInterfaceDetailW(static_cast<HDEVINFO>(info.get()), &interfaceData,
                                             nullptr, 0, &required, nullptr);
            if (required < sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W)) continue;
            std::vector<std::byte> storage(required);
            auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(storage.data());
            detail->cbSize = sizeof(*detail);
            if (SetupDiGetDeviceInterfaceDetailW(static_cast<HDEVINFO>(info.get()), &interfaceData,
                                                 detail, required, nullptr, nullptr) &&
                uniquePaths.insert(detail->DevicePath).second) {
                paths.emplace_back(detail->DevicePath);
            }
        }
    }
    return paths;
}

std::optional<Device> OpenDevice(std::size_t index) {
    auto paths = EnumerateDevicePaths();
    if (index >= paths.size()) {
        std::wcerr << L"Aucun appareil Sony DCR WinUSB à l'index " << index << L".\n";
        return std::nullopt;
    }

    HANDLE rawFile = CreateFileW(paths[index].c_str(), GENERIC_READ | GENERIC_WRITE,
                                 FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING,
                                 FILE_ATTRIBUTE_NORMAL | FILE_FLAG_OVERLAPPED, nullptr);
    if (rawFile == INVALID_HANDLE_VALUE) {
        const DWORD error = GetLastError();
        std::wcerr << L"CreateFile a échoué: " << ErrorMessage(error) << L" (" << error << L")\n";
        return std::nullopt;
    }
    UniqueHandle file(rawFile);

    WINUSB_INTERFACE_HANDLE rawUsb = nullptr;
    if (!WinUsb_Initialize(rawFile, &rawUsb)) {
        const DWORD error = GetLastError();
        std::wcerr << L"WinUsb_Initialize a échoué: " << ErrorMessage(error) << L" (" << error << L")\n";
        return std::nullopt;
    }
    return Device{paths[index], std::move(file), UniqueWinUsb(rawUsb)};
}

const wchar_t* PipeTypeName(USBD_PIPE_TYPE type) {
    switch (type) {
        case UsbdPipeTypeControl: return L"control";
        case UsbdPipeTypeIsochronous: return L"isochrone";
        case UsbdPipeTypeBulk: return L"bulk";
        case UsbdPipeTypeInterrupt: return L"interrupt";
        default: return L"inconnu";
    }
}

std::vector<PipeChoice> GetPipes(WINUSB_INTERFACE_HANDLE usb) {
    std::vector<PipeChoice> result;
    for (unsigned alt = 0; alt <= std::numeric_limits<UCHAR>::max(); ++alt) {
        USB_INTERFACE_DESCRIPTOR descriptor{};
        if (!WinUsb_QueryInterfaceSettings(usb, static_cast<UCHAR>(alt), &descriptor)) break;
        for (UCHAR index = 0; index < descriptor.bNumEndpoints; ++index) {
            WINUSB_PIPE_INFORMATION_EX pipe{};
            if (WinUsb_QueryPipeEx(usb, static_cast<UCHAR>(alt), index, &pipe))
                result.push_back(PipeChoice{static_cast<UCHAR>(alt), pipe});
        }
    }
    return result;
}

void PrintDescriptor(Device& device) {
    USB_DEVICE_DESCRIPTOR descriptor{};
    ULONG received = 0;
    if (WinUsb_GetDescriptor(device.usb.get(), USB_DEVICE_DESCRIPTOR_TYPE, 0, 0,
                             reinterpret_cast<PUCHAR>(&descriptor), sizeof(descriptor), &received)) {
        std::wcout << L"VID=" << std::hex << std::setw(4) << std::setfill(L'0') << descriptor.idVendor
                   << L" PID=" << std::setw(4) << descriptor.idProduct
                   << L" USB=" << std::setw(4) << descriptor.bcdUSB << std::dec << L"\n";
        std::wcout << L"Configurations=" << static_cast<unsigned>(descriptor.bNumConfigurations)
                   << L" Classe=0x" << std::hex << static_cast<unsigned>(descriptor.bDeviceClass)
                   << std::dec << L"\n";
    }

    USB_CONFIGURATION_DESCRIPTOR configuration{};
    received = 0;
    if (WinUsb_GetDescriptor(device.usb.get(), USB_CONFIGURATION_DESCRIPTOR_TYPE, 0, 0,
                             reinterpret_cast<PUCHAR>(&configuration), sizeof(configuration),
                             &received) && configuration.wTotalLength >= sizeof(configuration)) {
        std::vector<UCHAR> rawConfiguration(configuration.wTotalLength);
        if (WinUsb_GetDescriptor(device.usb.get(), USB_CONFIGURATION_DESCRIPTOR_TYPE, 0, 0,
                                 rawConfiguration.data(), static_cast<ULONG>(rawConfiguration.size()),
                                 &received)) {
            std::wcout << L"Descripteur de configuration brut (" << received << L" octets):\n";
            for (ULONG offset = 0; offset < received; offset += 16) {
                std::wcout << std::hex << std::setw(4) << std::setfill(L'0') << offset << L": ";
                const ULONG end = std::min<ULONG>(received, offset + 16);
                for (ULONG index = offset; index < end; ++index)
                    std::wcout << std::setw(2) << static_cast<unsigned>(rawConfiguration[index]) << L' ';
                std::wcout << L"\n";
            }
            std::wcout << std::dec;
        }
    }

    for (const auto& choice : GetPipes(device.usb.get())) {
        const auto& pipe = choice.pipe;
        std::wcout << L"alt=" << static_cast<unsigned>(choice.alternate)
                   << L" pipe=0x" << std::hex << std::setw(2) << std::setfill(L'0')
                   << static_cast<unsigned>(pipe.PipeId) << std::dec
                   << L" direction=" << (USB_ENDPOINT_DIRECTION_IN(pipe.PipeId) ? L"IN" : L"OUT")
                   << L" type=" << PipeTypeName(pipe.PipeType)
                   << L" maxPacket=" << pipe.MaximumPacketSize
                   << L" interval=" << static_cast<unsigned>(pipe.Interval)
                   << L" maxBytes/interval=" << pipe.MaximumBytesPerInterval << L"\n";
    }
}

std::optional<unsigned long> ParseNumber(const wchar_t* text) {
    wchar_t* end = nullptr;
    const unsigned long value = std::wcstoul(text, &end, 0);
    if (!text[0] || !end || *end != L'\0') return std::nullopt;
    return value;
}

bool ReadRegister(Device& device, USHORT index, UCHAR& value) {
    WINUSB_SETUP_PACKET setup{};
    setup.RequestType = 0xC0; // Device-to-host, vendor, device.
    setup.Request = 0x88;
    setup.Value = 0;
    setup.Index = index;
    setup.Length = 1;
    ULONG transferred = 0;
    if (!WinUsb_ControlTransfer(device.usb.get(), setup, &value, 1, &transferred, nullptr)) {
        const DWORD error = GetLastError();
        std::wcerr << L"Lecture du registre 0x" << std::hex << index << std::dec
                   << L" échouée: " << ErrorMessage(error) << L" (" << error << L")\n";
        return false;
    }
    if (transferred != 1) {
        std::wcerr << L"Réponse USB incomplète: " << transferred << L" octet(s).\n";
        return false;
    }
    return true;
}

bool WriteRegister(Device& device, USHORT index, UCHAR value) {
    WINUSB_SETUP_PACKET setup{};
    setup.RequestType = 0x40; // Host-to-device, vendor, device.
    setup.Request = 0x88;
    setup.Value = 0;
    setup.Index = index;
    setup.Length = 1;
    ULONG transferred = 0;
    if (!WinUsb_ControlTransfer(device.usb.get(), setup, &value, 1, &transferred, nullptr)) {
        const DWORD error = GetLastError();
        std::wcerr << L"Écriture du registre 0x" << std::hex << index << std::dec
                   << L" échouée: " << ErrorMessage(error) << L" (" << error << L")\n";
        return false;
    }
    return transferred == 1;
}

bool WriteRegisterBlock(Device& device, USHORT index, UCHAR* values, USHORT length) {
    WINUSB_SETUP_PACKET setup{};
    setup.RequestType = 0x40;
    setup.Request = 0x88;
    setup.Value = 0;
    setup.Index = index;
    setup.Length = length;
    ULONG transferred = 0;
    if (!WinUsb_ControlTransfer(device.usb.get(), setup, values, length, &transferred, nullptr)) {
        const DWORD error = GetLastError();
        std::wcerr << L"Écriture du bloc 0x" << std::hex << index << std::dec
                   << L" échouée: " << ErrorMessage(error) << L" (" << error << L")\n";
        return false;
    }
    return transferred == length;
}

template <std::size_t N>
bool WriteRegisters(Device& device, const std::array<USHORT, N>& indices,
                    const std::array<UCHAR, N>& values) {
    for (std::size_t i = 0; i < N; ++i) {
        if (!WriteRegister(device, indices[i], values[i])) return false;
    }
    return true;
}

bool StartSonyVideo(Device& device) {
    UCHAR chip = 0;
    if (!ReadRegister(device, 0x2D, chip) || chip != 0x2F) {
        std::wcerr << L"Révision Sony inattendue; activation annulée par sécurité.\n";
        return false;
    }

    // Exact register tables recovered from sonypvs1.sys on the supplied Sony CD.
    constexpr std::array<USHORT, 21> initIndices{
        0x00, 0x50, 0x55, 0x61, 0x7A, 0x06, 0x07, 0x0A, 0x0F, 0x20, 0x21,
        0x53, 0x54, 0x5E, 0x78, 0x79, 0x7C, 0x37, 0x51, 0x76, 0x23};
    constexpr std::array<UCHAR, 21> initValues{
        0x00, 0xC0, 0x80, 0x3F, 0x0F, 0x80, 0x02, 0xDF, 0x00, 0x41, 0x60,
        0x80, 0x02, 0x03, 0x60, 0x09, 0x10, 0x00, 0x00, 0x00, 0x00};

    if (!WriteRegister(device, 0x35, 0x00) ||
        !WriteRegister(device, 0x35, 0x06) ||
        !WriteRegister(device, 0x36, 0x01)) return false;
    Sleep(10);
    if (!WriteRegister(device, 0x36, 0x03) ||
        !WriteRegister(device, 0x35, 0x0F) ||
        !WriteRegisters(device, initIndices, initValues)) return false;
    // DevmanInit invokes PowerOn once more after loading the base table.
    if (!WriteRegister(device, 0x35, 0x06) ||
        !WriteRegister(device, 0x36, 0x01)) return false;
    Sleep(10);
    if (!WriteRegister(device, 0x36, 0x03) ||
        !WriteRegister(device, 0x35, 0x0F)) return false;

    constexpr std::array<USHORT, 6> sdramIndices{0x55, 0x5E, 0x60, 0x61, 0x68, 0x50};
    constexpr std::array<UCHAR, 6> sdramValues{0x88, 0x07, 0x00, 0x3F, 0x02, 0x24};
    if (!WriteRegister(device, 0x76, 0x30) ||
        !WriteRegisters(device, sdramIndices, sdramValues) ||
        !WriteRegister(device, 0x7E, 0x2F) ||
        !WriteRegister(device, 0x70, 0x30) ||
        !WriteRegister(device, 0x00, 0x00)) return false;

    // Status 0x2f selects Sony sensor profile 8 (PAL): 640x288 encoded source,
    // exposed by the legacy driver as a 640x480 YUY2 stream.
    constexpr std::array<USHORT, 3> colorIndices{0x00, 0x0F, 0x7A};
    constexpr std::array<UCHAR, 3> colorValues{0x00, 0x00, 0x5F};
    constexpr std::array<USHORT, 20> sizeIndices{
        0x00, 0x01, 0x02, 0x03, 0x0F, 0x04, 0x05, 0x06, 0x07, 0x08,
        0x09, 0x0A, 0x0B, 0x53, 0x54, 0x78, 0x79, 0x71, 0x72, 0x2C};
    constexpr std::array<UCHAR, 20> sizeValues{
        0x08, 0x98, 0x98, 0x80, 0x30, 0x00, 0x00, 0x80, 0x02, 0x08,
        0x00, 0x27, 0x01, 0x80, 0x02, 0xA0, 0x05, 0x45, 0x00, 0x01};
    if (!WriteRegisters(device, colorIndices, colorValues) ||
        !WriteRegisters(device, sizeIndices, sizeValues)) return false;

    constexpr std::array<UCHAR, 64> quantLuma{
        0x0A,0x07,0x06,0x0A,0x0E,0x18,0x1F,0x25,0x07,0x07,0x08,0x0B,0x10,0x23,0x24,0x21,
        0x08,0x08,0x0A,0x0E,0x18,0x22,0x29,0x22,0x08,0x0A,0x0D,0x11,0x1F,0x34,0x30,0x25,
        0x0B,0x0D,0x16,0x22,0x29,0x41,0x3E,0x2E,0x0E,0x15,0x21,0x26,0x31,0x3E,0x44,0x37,
        0x1D,0x26,0x2F,0x34,0x3E,0x49,0x48,0x3D,0x2B,0x37,0x39,0x3B,0x43,0x3C,0x3E,0x3B};
    constexpr std::array<UCHAR, 64> quantChroma{
        0x0A,0x0B,0x0E,0x1C,0x3B,0x3B,0x3B,0x3B,0x0B,0x0D,0x10,0x28,0x3B,0x3B,0x3B,0x3B,
        0x0E,0x10,0x22,0x3B,0x3B,0x3B,0x3B,0x3B,0x1C,0x28,0x3B,0x3B,0x3B,0x3B,0x3B,0x3B,
        0x3B,0x3B,0x3B,0x3B,0x3B,0x3B,0x3B,0x3B,0x3B,0x3B,0x3B,0x3B,0x3B,0x3B,0x3B,0x3B,
        0x3B,0x3B,0x3B,0x3B,0x3B,0x3B,0x3B,0x3B,0x3B,0x3B,0x3B,0x3B,0x3B,0x3B,0x3B,0x3B};
    std::array<UCHAR, 64> lumaTransposed{};
    std::array<UCHAR, 64> chromaTransposed{};
    for (std::size_t row = 0; row < 8; ++row) {
        for (std::size_t column = 0; column < 8; ++column) {
            lumaTransposed[row * 8 + column] = quantLuma[column * 8 + row];
            chromaTransposed[row * 8 + column] = quantChroma[column * 8 + row];
        }
    }
    for (int bank = 0; bank < 2; ++bank) {
        if (!WriteRegister(device, 0x70, bank == 0 ? 0x30 : 0x50) ||
            !WriteRegisterBlock(device, 0x40, lumaTransposed.data(), 64) ||
            !WriteRegisterBlock(device, 0xC0, chromaTransposed.data(), 64) ||
            !WriteRegister(device, 0x70, bank == 0 ? 0x50 : 0x30)) return false;
    }
    if (!WriteRegister(device, 0x73, 0x80) ||
        !WriteRegister(device, 0x7C, 0x24) ||
        !WriteRegister(device, 0x70, 0x30) ||
        !WriteRegister(device, 0x2B, 0x01) || // PAL 25 fps (highest full-size rate in Sony's driver).
        !WriteRegister(device, 0x27, 0xFF) || // 1023 bytes/USB frame, divided by four.
        !WriteRegister(device, 0x28, 0xFF)) return false;

    // Encoder reset, SDRAM reset, then video gate on (same order as CaptureStart).
    if (!WriteRegister(device, 0x73, 0x01) ||
        !WriteRegister(device, 0x5E, 0x03) ||
        !WriteRegister(device, 0x5E, 0x07) ||
        !WriteRegister(device, 0x70, 0x31) ||
        !WriteRegister(device, 0x00, 0x09)) return false;

    std::wcout << L"Pont vidéo Sony initialisé (profil PAL type 8, source 640x288, 25 i/s).\n";
    return true;
}

bool StopSonyVideo(Device& device) {
    const bool ok = WriteRegister(device, 0x70, 0x30) && WriteRegister(device, 0x00, 0x00);
    if (ok) std::wcout << L"Flux vidéo Sony arrêté.\n";
    return ok;
}

bool CaptureConventional(Device& device, const PipeChoice& choice, std::ofstream& output,
                         std::chrono::steady_clock::time_point deadline) {
    ULONG timeout = 1000;
    WinUsb_SetPipePolicy(device.usb.get(), choice.pipe.PipeId, PIPE_TRANSFER_TIMEOUT,
                         sizeof(timeout), &timeout);
    std::vector<UCHAR> buffer(std::max<ULONG>(65536, choice.pipe.MaximumPacketSize));
    std::uint64_t total = 0;
    while (std::chrono::steady_clock::now() < deadline) {
        ULONG bytesRead = 0;
        if (!WinUsb_ReadPipe(device.usb.get(), choice.pipe.PipeId, buffer.data(),
                             static_cast<ULONG>(buffer.size()), &bytesRead, nullptr)) {
            const DWORD error = GetLastError();
            if (error == ERROR_SEM_TIMEOUT) continue;
            std::wcerr << L"Lecture interrompue: " << ErrorMessage(error) << L" (" << error << L")\n";
            return false;
        }
        output.write(reinterpret_cast<const char*>(buffer.data()), bytesRead);
        total += bytesRead;
    }
    std::wcout << L"Capture terminée: " << total << L" octets.\n";
    return output.good();
}

bool CaptureIsochronous(Device& device, const PipeChoice& choice, std::ofstream& output,
                        std::chrono::steady_clock::time_point deadline) {
    const ULONG bytesPerInterval = choice.pipe.MaximumBytesPerInterval
        ? choice.pipe.MaximumBytesPerInterval : choice.pipe.MaximumPacketSize;
    if (!bytesPerInterval) {
        std::wcerr << L"Taille de paquet isochrone invalide.\n";
        return false;
    }

    // Keep several transfers queued at all times. A single synchronous transfer
    // leaves gaps between submissions and loses most of a full-speed video stream.
    constexpr ULONG packetsPerTransfer = 32;
    constexpr std::size_t transferCount = 8;
    const ULONG transferSize = bytesPerInterval * packetsPerTransfer;
    const ULONG bufferSize = transferSize * static_cast<ULONG>(transferCount);
    UniqueVirtualMemory memory(VirtualAlloc(nullptr, bufferSize, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!memory) {
        std::wcerr << L"VirtualAlloc a échoué.\n";
        return false;
    }
    WINUSB_ISOCH_BUFFER_HANDLE rawIsoch = nullptr;
    if (!WinUsb_RegisterIsochBuffer(device.usb.get(), choice.pipe.PipeId,
                                    static_cast<PUCHAR>(memory.get()), bufferSize, &rawIsoch)) {
        const DWORD error = GetLastError();
        std::wcerr << L"WinUsb_RegisterIsochBuffer a échoué: " << ErrorMessage(error) << L"\n";
        return false;
    }
    UniqueIsochBuffer isoch(rawIsoch);
    struct Transfer {
        OVERLAPPED overlapped{};
        UniqueHandle event;
        std::vector<USBD_ISO_PACKET_DESCRIPTOR> packets =
            std::vector<USBD_ISO_PACKET_DESCRIPTOR>(32);
        bool active = false;
    };
    std::array<Transfer, transferCount> transfers;
    for (auto& transfer : transfers) {
        transfer.event.reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        if (!transfer.event) return false;
        transfer.overlapped.hEvent = transfer.event.get();
    }

    std::uint64_t total = 0;
    bool diagnosticsPrinted = false;

    auto submit = [&](std::size_t index, BOOL continueStream) {
        auto& transfer = transfers[index];
        ResetEvent(transfer.event.get());
        transfer.overlapped = {};
        transfer.overlapped.hEvent = transfer.event.get();
        std::fill(transfer.packets.begin(), transfer.packets.end(),
                  USBD_ISO_PACKET_DESCRIPTOR{});
        const BOOL submitted = WinUsb_ReadIsochPipeAsap(
            isoch.get(), static_cast<ULONG>(index) * transferSize, transferSize,
            continueStream, packetsPerTransfer, transfer.packets.data(),
            &transfer.overlapped);
        if (!submitted && GetLastError() != ERROR_IO_PENDING) {
            const DWORD error = GetLastError();
            std::wcerr << L"Soumission isochrone échouée: " << ErrorMessage(error) << L" (" << error << L")\n";
            return false;
        }
        transfer.active = true;
        return true;
    };

    for (std::size_t i = 0; i < transferCount; ++i) {
        if (!submit(i, i == 0 ? FALSE : TRUE)) return false;
    }

    bool ok = true;
    std::size_t current = 0;
    while (std::chrono::steady_clock::now() < deadline) {
        auto& transfer = transfers[current];
        const DWORD wait = WaitForSingleObject(transfer.event.get(), 2000);
        if (wait == WAIT_TIMEOUT) {
            std::wcerr << L"Délai dépassé sur le pipe isochrone.\n";
            ok = false;
            break;
        }
        ULONG ignored = 0;
        if (!WinUsb_GetOverlappedResult(device.usb.get(), &transfer.overlapped, &ignored, FALSE)) {
            const DWORD error = GetLastError();
            std::wcerr << L"Résultat isochrone invalide: " << ErrorMessage(error) << L"\n";
            transfer.active = false;
            ok = false;
            break;
        }
        transfer.active = false;
        const auto* bytes = static_cast<const UCHAR*>(memory.get()) +
                            static_cast<ULONG>(current) * transferSize;
        if (!diagnosticsPrinted) {
            std::wcerr << L"Packets:";
            for (std::size_t i = 0; i < std::min<std::size_t>(transfer.packets.size(), 8); ++i)
                std::wcerr << L" [" << static_cast<unsigned long>(i) << L":status=0x"
                           << std::hex << static_cast<unsigned long>(transfer.packets[i].Status)
                           << std::dec << L",len="
                           << static_cast<unsigned long>(transfer.packets[i].Length) << L"]";
            std::wcerr << L"\n";
            diagnosticsPrinted = true;
        }
        for (const auto& packet : transfer.packets) {
            if (packet.Status == USBD_STATUS_SUCCESS && packet.Length) {
                output.write(reinterpret_cast<const char*>(bytes + packet.Offset), packet.Length);
                total += packet.Length;
            }
        }
        if (!output.good() || !submit(current, TRUE)) {
            ok = false;
            break;
        }
        current = (current + 1) % transferCount;
    }

    for (auto& transfer : transfers) {
        if (transfer.active) CancelIoEx(device.file.get(), &transfer.overlapped);
    }
    for (auto& transfer : transfers) {
        if (transfer.active) {
            WaitForSingleObject(transfer.event.get(), INFINITE);
            transfer.active = false;
        }
    }
    std::wcout << L"Capture isochrone terminée: " << total << L" octets.\n";
    return ok && output.good();
}

std::wstring AudioDeviceName(IMMDevice* device) {
    ComPtr<IPropertyStore> properties;
    if (FAILED(device->OpenPropertyStore(STGM_READ, &properties))) return {};
    PROPVARIANT value;
    PropVariantInit(&value);
    std::wstring name;
    if (SUCCEEDED(properties->GetValue(PKEY_Device_FriendlyName, &value)) &&
        value.vt == VT_LPWSTR && value.pwszVal) {
        name = value.pwszVal;
    }
    PropVariantClear(&value);
    return name;
}

ComPtr<IMMDevice> FindAudioCaptureDevice(const std::wstring& namePart, bool listOnly) {
    ComPtr<IMMDeviceEnumerator> enumerator;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                IID_PPV_ARGS(&enumerator)))) return {};
    ComPtr<IMMDeviceCollection> collection;
    if (FAILED(enumerator->EnumAudioEndpoints(eCapture, DEVICE_STATE_ACTIVE, &collection))) return {};
    UINT count = 0;
    collection->GetCount(&count);
    ComPtr<IMMDevice> selected;
    for (UINT index = 0; index < count; ++index) {
        ComPtr<IMMDevice> device;
        if (FAILED(collection->Item(index, &device))) continue;
        const std::wstring name = AudioDeviceName(device.Get());
        std::wcout << L"[audio " << index << L"] " << name << L"\n";
        if (!listOnly && !selected && name.find(namePart) != std::wstring::npos)
            selected = device;
    }
    return selected;
}

void WriteU32(std::ofstream& output, std::uint32_t value) {
    output.write(reinterpret_cast<const char*>(&value), sizeof(value));
}

bool CaptureAudio(const std::wstring& path, unsigned long seconds,
                  const std::wstring& namePart = L"USB Audio Device") {
    const HRESULT initialized = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool uninitialize = SUCCEEDED(initialized);
    if (FAILED(initialized) && initialized != RPC_E_CHANGED_MODE) {
        std::wcerr << L"Initialisation audio Windows échouée.\n";
        return false;
    }

    auto device = FindAudioCaptureDevice(namePart, false);
    if (!device) {
        std::wcerr << L"Entrée audio contenant « " << namePart << L" » introuvable.\n";
        if (uninitialize) CoUninitialize();
        return false;
    }
    std::wcout << L"Entrée audio choisie: " << AudioDeviceName(device.Get()) << L"\n";

    ComPtr<IAudioClient> client;
    WAVEFORMATEX* format = nullptr;
    HRESULT result = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
                                      reinterpret_cast<void**>(client.GetAddressOf()));
    if (SUCCEEDED(result)) result = client->GetMixFormat(&format);
    if (SUCCEEDED(result)) {
        result = client->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_NOPERSIST,
                                    10'000'000, 0, format, nullptr);
    }
    ComPtr<IAudioCaptureClient> capture;
    if (SUCCEEDED(result)) result = client->GetService(IID_PPV_ARGS(&capture));
    if (FAILED(result) || !format) {
        std::wcerr << L"Ouverture de l'entrée audio échouée: 0x" << std::hex << result << std::dec << L"\n";
        if (format) CoTaskMemFree(format);
        if (uninitialize) CoUninitialize();
        return false;
    }

    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    if (!output) {
        CoTaskMemFree(format);
        if (uninitialize) CoUninitialize();
        return false;
    }
    const std::uint32_t formatSize = sizeof(WAVEFORMATEX) + format->cbSize;
    output.write("RIFF", 4); WriteU32(output, 0); output.write("WAVE", 4);
    output.write("fmt ", 4); WriteU32(output, formatSize);
    output.write(reinterpret_cast<const char*>(format), formatSize);
    output.write("data", 4);
    const auto dataSizePosition = output.tellp();
    WriteU32(output, 0);
    const auto dataStart = output.tellp();

    result = client->Start();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
    while (SUCCEEDED(result) && std::chrono::steady_clock::now() < deadline) {
        UINT32 packetFrames = 0;
        result = capture->GetNextPacketSize(&packetFrames);
        while (SUCCEEDED(result) && packetFrames) {
            BYTE* data = nullptr;
            UINT32 frames = 0;
            DWORD flags = 0;
            result = capture->GetBuffer(&data, &frames, &flags, nullptr, nullptr);
            if (FAILED(result)) break;
            const std::size_t bytes = static_cast<std::size_t>(frames) * format->nBlockAlign;
            if (flags & AUDCLNT_BUFFERFLAGS_SILENT) {
                std::vector<char> silence(bytes, 0);
                output.write(silence.data(), static_cast<std::streamsize>(silence.size()));
            } else {
                output.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(bytes));
            }
            capture->ReleaseBuffer(frames);
            result = capture->GetNextPacketSize(&packetFrames);
        }
        Sleep(5);
    }
    client->Stop();
    const auto end = output.tellp();
    const auto dataBytes = static_cast<std::uint32_t>(end - dataStart);
    output.seekp(dataSizePosition); WriteU32(output, dataBytes);
    output.seekp(4); WriteU32(output, static_cast<std::uint32_t>(end) - 8);
    output.close();
    CoTaskMemFree(format);
    if (uninitialize) CoUninitialize();
    std::wcout << L"Capture audio terminée: " << dataBytes << L" octets.\n";
    return SUCCEEDED(result);
}

void Usage() {
    std::wcout <<
        L"Sony DCR USB research tool\n\n"
        L"  sony-usb-tool list\n"
        L"  sony-usb-tool inspect [device-index]\n"
        L"  sony-usb-tool reg-read <registre> [device-index]\n"
        L"  sony-usb-tool stream-start [device-index]\n"
        L"  sony-usb-tool stream-stop [device-index]\n"
        L"  sony-usb-tool audio-list\n"
        L"  sony-usb-tool audio-capture <fichier.wav> [secondes] [nom-partiel]\n"
        L"  sony-usb-tool record-test <pipe-id> <fichier.raw> [secondes] [device-index] [alt] [audio.wav]\n"
        L"  sony-usb-tool capture <pipe-id> <fichier.raw> [secondes] [device-index] [alt]\n\n"
        L"Exemple: sony-usb-tool reg-read 0x70\n";
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc < 2) {
        Usage();
        return 2;
    }
    const std::wstring command = argv[1];
    if (command == L"audio-list") {
        const HRESULT initialized = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        FindAudioCaptureDevice(L"", true);
        if (SUCCEEDED(initialized)) CoUninitialize();
        return 0;
    }
    if (command == L"audio-capture") {
        if (argc < 3) { Usage(); return 2; }
        const auto seconds = argc >= 4 ? ParseNumber(argv[3]) : std::optional<unsigned long>(10);
        if (!seconds) { Usage(); return 2; }
        const std::wstring namePart = argc >= 5 ? argv[4] : L"USB Audio Device";
        return CaptureAudio(argv[2], *seconds, namePart) ? 0 : 1;
    }
    if (command == L"list") {
        const auto paths = EnumerateDevicePaths();
        if (paths.empty()) {
            std::wcout << L"Aucun appareil associé au pilote Sony DCR WinUSB.\n";
            return 1;
        }
        for (std::size_t i = 0; i < paths.size(); ++i)
            std::wcout << L"[" << i << L"] " << paths[i] << L"\n";
        return 0;
    }

    if (command == L"inspect") {
        const auto index = argc >= 3 ? ParseNumber(argv[2]) : std::optional<unsigned long>(0);
        if (!index) { Usage(); return 2; }
        auto device = OpenDevice(*index);
        if (!device) return 1;
        std::wcout << L"Chemin: " << device->path << L"\n";
        PrintDescriptor(*device);
        return 0;
    }

    if (command == L"reg-read") {
        if (argc < 3) { Usage(); return 2; }
        const auto reg = ParseNumber(argv[2]);
        const auto index = argc >= 4 ? ParseNumber(argv[3]) : std::optional<unsigned long>(0);
        if (!reg || *reg > 0xffff || !index) { Usage(); return 2; }
        auto device = OpenDevice(*index);
        if (!device) return 1;
        UCHAR value = 0;
        if (!ReadRegister(*device, static_cast<USHORT>(*reg), value)) return 1;
        std::wcout << L"registre[0x" << std::hex << std::setw(4) << std::setfill(L'0')
                   << *reg << L"] = 0x" << std::setw(2) << static_cast<unsigned>(value)
                   << std::dec << L"\n";
        return 0;
    }

    if (command == L"stream-start" || command == L"stream-stop") {
        const auto index = argc >= 3 ? ParseNumber(argv[2]) : std::optional<unsigned long>(0);
        if (!index) { Usage(); return 2; }
        auto device = OpenDevice(*index);
        if (!device) return 1;
        const bool ok = command == L"stream-start" ? StartSonyVideo(*device)
                                                    : StopSonyVideo(*device);
        return ok ? 0 : 1;
    }

    if (command == L"capture" || command == L"record-test") {
        if (argc < 4) { Usage(); return 2; }
        const auto pipeId = ParseNumber(argv[2]);
        const auto seconds = argc >= 5 ? ParseNumber(argv[4]) : std::optional<unsigned long>(10);
        const auto index = argc >= 6 ? ParseNumber(argv[5]) : std::optional<unsigned long>(0);
        const auto requestedAlt = argc >= 7 ? ParseNumber(argv[6]) : std::optional<unsigned long>{};
        if (!pipeId || *pipeId > 0xff || !seconds || !index ||
            (argc >= 7 && (!requestedAlt || *requestedAlt > 0xff))) { Usage(); return 2; }
        auto device = OpenDevice(*index);
        if (!device) return 1;
        auto pipes = GetPipes(device->usb.get());
        const auto found = std::max_element(pipes.begin(), pipes.end(), [&](const PipeChoice& left,
                                                                            const PipeChoice& right) {
            const bool leftMatch = left.pipe.PipeId == static_cast<UCHAR>(*pipeId) &&
                                   USB_ENDPOINT_DIRECTION_IN(left.pipe.PipeId) &&
                                   (!requestedAlt || left.alternate == *requestedAlt);
            const bool rightMatch = right.pipe.PipeId == static_cast<UCHAR>(*pipeId) &&
                                    USB_ENDPOINT_DIRECTION_IN(right.pipe.PipeId) &&
                                    (!requestedAlt || right.alternate == *requestedAlt);
            if (leftMatch != rightMatch) return !leftMatch && rightMatch;
            return left.pipe.MaximumBytesPerInterval < right.pipe.MaximumBytesPerInterval;
        });
        if (found == pipes.end() || found->pipe.PipeId != static_cast<UCHAR>(*pipeId) ||
            !USB_ENDPOINT_DIRECTION_IN(found->pipe.PipeId) ||
            found->pipe.MaximumBytesPerInterval == 0 ||
            (requestedAlt && found->alternate != *requestedAlt)) {
            std::wcerr << L"Pipe IN 0x" << std::hex << *pipeId << L" introuvable. Lancez inspect.\n";
            return 1;
        }
        std::wcout << L"Utilisation de alt=" << static_cast<unsigned>(found->alternate)
                   << L", pipe=0x" << std::hex << static_cast<unsigned>(found->pipe.PipeId)
                   << std::dec << L", " << found->pipe.MaximumBytesPerInterval
                   << L" octets/intervalle.\n";
        if (!WinUsb_SetCurrentAlternateSetting(device->usb.get(), found->alternate)) {
            const DWORD error = GetLastError();
            std::wcerr << L"Impossible d'activer alt=" << static_cast<unsigned>(found->alternate)
                       << L": " << ErrorMessage(error) << L"\n";
            return 1;
        }
        // The Sony driver prepares/selects the isochronous alternate setting
        // before it sends ToDeviceCaptureStart. The camera otherwise emits only
        // a few startup packets and then goes quiet.
        if (command == L"record-test" && !StartSonyVideo(*device)) return 1;
        std::ofstream output(argv[3], std::ios::binary | std::ios::trunc);
        if (!output) {
            std::wcerr << L"Impossible de créer le fichier de sortie.\n";
            return 1;
        }
        bool audioOk = true;
        std::thread audioThread;
        if (command == L"record-test" && argc >= 8) {
            const std::wstring audioPath = argv[7];
            audioThread = std::thread([&audioOk, audioPath, seconds] {
                audioOk = CaptureAudio(audioPath, *seconds);
            });
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(*seconds);
        const bool ok = found->pipe.PipeType == UsbdPipeTypeIsochronous
            ? CaptureIsochronous(*device, *found, output, deadline)
            : CaptureConventional(*device, *found, output, deadline);
        if (audioThread.joinable()) audioThread.join();
        return ok && audioOk ? 0 : 1;
    }

    Usage();
    return 2;
}
