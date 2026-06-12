#pragma once

#include "../shared/shared.hpp"

// Kernel-side ALPC server. Replies go directly to request.reply_address
// via MmCopyVirtualMemory, not through the ALPC message path.

namespace ipcs_km
{
    HANDLE g_port_handle = nullptr;
    bool   g_running     = false;

    inline NTSTATUS create_port()
    {
        UNICODE_STRING port_name;
        RtlInitUnicodeString(&port_name, IPCS_PORT_NAME);

        OBJECT_ATTRIBUTES attr;
        InitializeObjectAttributes(&attr, &port_name, OBJ_KERNEL_HANDLE | OBJ_CASE_INSENSITIVE, NULL, NULL);

        ALPC_PORT_ATTRIBUTES port_attr = {};
        port_attr.MaxMessageLength = sizeof(KERNEL_REQUEST) + 0x100;

        return ZwAlpcCreatePort(&g_port_handle, &attr, &port_attr);
    }

    inline void reply_to_request(KERNEL_REQUEST* req, uint64_t result)
    {
        KERNEL_REPLY reply = { result, IPCS_REPLIED };

        PEPROCESS proc = nullptr;
        if (!NT_SUCCESS(PsLookupProcessByProcessId(
            reinterpret_cast<HANDLE>(req->copy_memory.target_process_id), &proc)))
            return;

        SIZE_T written = 0;
        MmCopyVirtualMemory(PsGetCurrentProcess(), &reply,
                            proc, reinterpret_cast<void*>(req->reply_address),
                            sizeof(KERNEL_REPLY), UserMode, &written);

        ObDereferenceObject(proc);
    }

    inline void handle_request(KERNEL_REQUEST* req)
    {
        switch (req->type)
        {
        case request_index::copy_memory:
        {
            PEPROCESS src = nullptr, dst = nullptr;
            PsLookupProcessByProcessId(reinterpret_cast<HANDLE>(req->copy_memory.source_process_id), &src);
            PsLookupProcessByProcessId(reinterpret_cast<HANDLE>(req->copy_memory.target_process_id), &dst);

            SIZE_T copied = 0;
            NTSTATUS status = STATUS_UNSUCCESSFUL;
            if (src && dst)
                status = MmCopyVirtualMemory(
                    src, reinterpret_cast<void*>(req->copy_memory.source_address),
                    dst, reinterpret_cast<void*>(req->copy_memory.target_address),
                    req->copy_memory.size, UserMode, &copied);

            if (src) ObDereferenceObject(src);
            if (dst) ObDereferenceObject(dst);
            reply_to_request(req, NT_SUCCESS(status) ? copied : 0);
            break;
        }
        case request_index::process_base_address:
        {
            PEPROCESS proc = nullptr;
            uint64_t base = 0;
            if (NT_SUCCESS(PsLookupProcessByProcessId(
                reinterpret_cast<HANDLE>(req->base_address.process_id), &proc)))
            {
                base = reinterpret_cast<uint64_t>(PsGetProcessSectionBaseAddress(proc));
                ObDereferenceObject(proc);
            }
            reply_to_request(req, base);
            break;
        }
        case request_index::close_server:
            g_running = false;
            reply_to_request(req, 1);
            break;
        default:
            reply_to_request(req, 0);
            break;
        }
    }

    // Main server loop. Runs in a system thread.
    inline void wait_on_client(PVOID)
    {
        NTSTATUS status = create_port();
        if (!NT_SUCCESS(status)) return;

        g_running = true;

        while (g_running)
        {
            // Wait for a connection or message.
            // Buffer sized for the largest possible request.
            uint8_t msg_buf[sizeof(PORT_MESSAGE) + sizeof(KERNEL_REQUEST)] = {};
            PORT_MESSAGE* msg = reinterpret_cast<PORT_MESSAGE*>(msg_buf);

            status = ZwAlpcSendWaitReceivePort(g_port_handle, 0, nullptr, nullptr, msg, nullptr, nullptr, nullptr);
            if (!NT_SUCCESS(status)) break;

            if (msg->u2.s2.Type == LPC_CONNECTION_REQUEST)
            {
                // Accept the incoming connection.
                HANDLE client_handle = nullptr;
                ZwAlpcAcceptConnectPort(&client_handle, g_port_handle, 0,
                    nullptr, nullptr, nullptr, msg, nullptr, TRUE);
                continue;
            }

            if (msg->u2.s2.Type == LPC_PORT_CLOSED ||
                msg->u2.s2.Type == LPC_CLIENT_DIED)
            {
                continue;
            }

            auto* req = reinterpret_cast<KERNEL_REQUEST*>(msg + 1);
            handle_request(req);
        }

        ZwAlpcDisconnectPort(g_port_handle, 0);
        ZwClose(g_port_handle);
        g_port_handle = nullptr;
    }
}
