#pragma once

#include "../shared/shared.hpp"
#include <Windows.h>
#include <thread>
#include <chrono>

// NT function declarations not in the SDK.
extern "C" NTSTATUS NTAPI NtAlpcConnectPort(
    PHANDLE PortHandle, PUNICODE_STRING PortName,
    POBJECT_ATTRIBUTES ObjectAttributes, PALPC_PORT_ATTRIBUTES PortAttributes,
    ULONG Flags, PSID RequiredServerSid, PPORT_MESSAGE ConnectionMessage,
    PULONG BufferLength, PALPC_MESSAGE_ATTRIBUTES OutMessageAttributes,
    PALPC_MESSAGE_ATTRIBUTES InMessageAttributes, PLARGE_INTEGER Timeout);

extern "C" NTSTATUS NTAPI NtAlpcSendWaitReceivePort(
    HANDLE PortHandle, ULONG Flags, PPORT_MESSAGE SendMessage,
    PALPC_MESSAGE_ATTRIBUTES SendMessageAttributes,
    PPORT_MESSAGE ReceiveMessage, PULONG BufferLength,
    PALPC_MESSAGE_ATTRIBUTES ReceiveMessageAttributes, PLARGE_INTEGER Timeout);

extern "C" NTSTATUS NTAPI NtAlpcDisconnectPort(HANDLE PortHandle, ULONG Flags);

class ipcs_client
{
public:
    bool Connect()
    {
        UNICODE_STRING port_name;
        RtlInitUnicodeString(&port_name, IPCS_PORT_NAME);

        OBJECT_ATTRIBUTES attr;
        InitializeObjectAttributes(&attr, &port_name, 0, NULL, NULL);

        ALPC_PORT_ATTRIBUTES port_attr = {};
        port_attr.MaxMessageLength = sizeof(KERNEL_REQUEST) + 0x100;

        uint8_t msg_buf[sizeof(PORT_MESSAGE) + sizeof(KERNEL_REQUEST)] = {};
        PORT_MESSAGE* msg = reinterpret_cast<PORT_MESSAGE*>(msg_buf);
        msg->u1.s1.TotalLength = sizeof(PORT_MESSAGE);

        ULONG buf_len = sizeof(msg_buf);
        NTSTATUS status = NtAlpcConnectPort(&m_handle, &port_name, &attr,
            &port_attr, 0, nullptr, msg, &buf_len, nullptr, nullptr, nullptr);

        return NT_SUCCESS(status);
    }

    void Disconnect()
    {
        if (m_handle)
        {
            NtAlpcDisconnectPort(m_handle, 0);
            m_handle = nullptr;
        }
    }

    bool SendRequest(KERNEL_REQUEST& req, KERNEL_REPLY& out)
    {
        // Usermode allocates the reply struct and passes its address to the kernel.
        // The kernel writes the result directly via MmCopyVirtualMemory,
        // bypassing the ALPC message path entirely.
        KERNEL_REPLY reply = {};
        req.reply_address = reinterpret_cast<uint64_t>(&reply);

        uint8_t msg_buf[sizeof(PORT_MESSAGE) + sizeof(KERNEL_REQUEST)] = {};
        PORT_MESSAGE* msg = reinterpret_cast<PORT_MESSAGE*>(msg_buf);
        msg->u1.s1.TotalLength    = static_cast<SHORT>(sizeof(PORT_MESSAGE) + sizeof(KERNEL_REQUEST));
        msg->u1.s1.DataLength     = static_cast<SHORT>(sizeof(KERNEL_REQUEST));

        memcpy(msg + 1, &req, sizeof(KERNEL_REQUEST));

        NTSTATUS status = NtAlpcSendWaitReceivePort(m_handle, 0,
            msg, nullptr, nullptr, nullptr, nullptr, nullptr);

        if (!NT_SUCCESS(status)) return false;

        // Spin until the kernel has written the result.
        using namespace std::chrono_literals;
        while (reply.responded != IPCS_REPLIED)
            std::this_thread::sleep_for(std::chrono::nanoseconds(0));

        out = reply;
        return true;
    }

    template<typename T>
    bool ReadMemory(uint64_t src_pid, uint64_t tgt_pid, uint64_t address, T& out)
    {
        KERNEL_REQUEST req = {};
        req.type = request_index::copy_memory;
        req.copy_memory.source_process_id = src_pid;
        req.copy_memory.target_process_id = tgt_pid;
        req.copy_memory.source_address    = address;
        req.copy_memory.target_address    = reinterpret_cast<uint64_t>(&out);
        req.copy_memory.size              = sizeof(T);

        KERNEL_REPLY reply;
        return SendRequest(req, reply) && reply.result == sizeof(T);
    }

    template<typename T>
    bool WriteMemory(uint64_t src_pid, uint64_t tgt_pid, uint64_t address, const T& value)
    {
        T local = value;
        KERNEL_REQUEST req = {};
        req.type = request_index::copy_memory;
        req.copy_memory.source_process_id = tgt_pid;
        req.copy_memory.target_process_id = src_pid;
        req.copy_memory.source_address    = reinterpret_cast<uint64_t>(&local);
        req.copy_memory.target_address    = address;
        req.copy_memory.size              = sizeof(T);

        KERNEL_REPLY reply;
        return SendRequest(req, reply) && reply.result == sizeof(T);
    }

private:
    HANDLE m_handle = nullptr;
};
