// Native capture consumer. Only submit and beforeResize touch the game's render path.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

struct ID3D12Device;
struct ID3D12CommandQueue;
struct ID3D12Resource;

namespace capture {

struct Result {
    uint32_t id;
    std::string data;   // JPEG data URI on success
    std::string error;  // empty on success
};

// The script thread owns callback routing. Zero means no queue slot was available.
uint32_t request(uint32_t width, float quality, std::string error = {});
void cancel(uint32_t id);
std::vector<Result> takeResults();

// A borrowed game back buffer in PRESENT state. No wait or CPU pixel access at Present.
bool pending();
void submit(ID3D12Device* device, ID3D12CommandQueue* queue, ID3D12Resource* buffer, uint32_t colorSpace);
bool beforeResize(uint32_t ms);

}  // namespace capture
