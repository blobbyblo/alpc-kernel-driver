#pragma once

#include <cstdint>

#define IPCS_PORT_NAME L"\\IPCS_Port"

// Reply sentinel written by the kernel before calling MmCopyVirtualMemory.
// Usermode spins on `responded` until it sees this value.
#define IPCS_REPLIED 1337u

enum request_index : uint32_t
{
    copy_memory          = 0,
    allocate_memory      = 1,
    free_memory          = 2,
    protect_memory       = 3,
    process_base_address = 4,
    process_module_address = 5,
    close_server         = 6,
};

struct KERNEL_REQUEST
{
    request_index type;
    uint64_t      reply_address; // usermode buffer; kernel writes the reply here directly

    union
    {
        struct
        {
            uint64_t source_process_id;
            uint64_t target_process_id;
            uint64_t source_address;
            uint64_t target_address;
            uint64_t size;
        } copy_memory;

        struct
        {
            uint64_t process_id;
            uint64_t size;
            uint32_t type;       // MEM_COMMIT | MEM_RESERVE
            uint32_t protect;    // PAGE_*
        } allocate_memory;

        struct
        {
            uint64_t process_id;
            uint64_t address;
        } free_memory;

        struct
        {
            uint64_t process_id;
            uint64_t address;
            uint64_t size;
            uint32_t new_protect;
        } protect_memory;

        struct
        {
            uint64_t process_id;
        } base_address;

        struct
        {
            uint64_t process_id;
            wchar_t  module_name[64];
        } module_address;
    };
};

struct KERNEL_REPLY
{
    uint64_t result;
    uint32_t responded; // set to IPCS_REPLIED by kernel when done
};
