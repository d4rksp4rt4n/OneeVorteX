// onechanbara - the shaders the game uses, added to ReXGlue's shader cache as the game starts.

#include "shader_list.h"

#include <cstdint>
#include <cstring>
#include <exception>
#include <format>
#include <fstream>
#include <iterator>
#include <set>
#include <stdexcept>
#include <string_view>

#include <rex/kernel/guest_memory.h>

namespace onechanbara {
namespace {

namespace fs = std::filesystem;

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wc23-extensions"
constexpr unsigned char kList[] = {
#embed "shader_list.bin"
};
#pragma clang diagnostic pop
constexpr uint32_t kImage = 0x82000000;
constexpr std::string_view kShaderHeader{"XESH\x20\x20\x12\x19", 8};  // ShaderStoredHeader::kVersion
constexpr size_t kPipelineHeader = 12, kPipeline = 72;                // PipelineStoredDescription

template <typename T>
T Take(std::string_view& from) {
  T value;
  if (from.size() < sizeof(T)) throw std::runtime_error("the list is cut short");
  std::memcpy(&value, from.data(), sizeof(T));
  from.remove_prefix(sizeof(T));
  return value;
}
template <typename T>
void Put(std::string& to, T value) {
  to.append(reinterpret_cast<const char*>(&value), sizeof(T));
}

std::string Bytes(const fs::path& file) {
  std::ifstream in(file, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), {}};
}
void Append(const fs::path& file, const std::string& bytes) {
  std::ofstream out(file, std::ios::binary | std::ios::app);
  out.write(bytes.data(), std::streamsize(bytes.size()));
  out.close();
  if (!out) throw std::runtime_error("cannot write " + file.filename().string());
}

}  // namespace

std::string AddKnownShaders(const rex::kernel::GuestMemory& memory, const fs::path& cache_root) try {
  std::string_view list(reinterpret_cast<const char*>(kList), sizeof(kList));
  const auto shader_count = Take<uint32_t>(list), pipeline_count = Take<uint32_t>(list);
  const fs::path folder = cache_root / "shaders" / "shareable";
  const fs::path shader_file = folder / "445007EA.xsh", pipeline_file = folder / "445007EA.rtv.d3d12.xpso";
  fs::create_directories(folder);

  // What the cache has. A file ReXGlue won't accept (another version, or cut short) is left for it to repair,
  // and completed the next time.
  const std::string shaders = Bytes(shader_file);
  std::set<uint64_t> known;
  if (!shaders.empty()) {
    if (!shaders.starts_with(kShaderHeader)) return {};
    for (std::string_view rest = std::string_view(shaders).substr(kShaderHeader.size()); !rest.empty();) {
      if (rest.size() < 12) return {};
      known.insert(Take<uint64_t>(rest));
      const size_t size = size_t(Take<uint32_t>(rest) & 0x7FFFFFFF) * 4;
      if (rest.size() < size) return {};
      rest.remove_prefix(size);
    }
  }
  std::string add(shaders.empty() ? kShaderHeader : "");
  size_t added_shaders = 0, added_pipelines = 0;
  for (uint32_t i = 0; i < shader_count; ++i) {
    const auto offset = Take<uint32_t>(list), size = Take<uint32_t>(list);
    const auto hash = Take<uint64_t>(list);
    std::string code;
    for (uint32_t at = 0; at < (size & 0x7FFFFFFF); ++at) {
      const auto word = memory.Load<uint32_t>(kImage + offset + at * 4);
      if (!word) throw std::runtime_error(word.error().message);
      Put(code, *word);
    }
    for (auto changes = Take<uint32_t>(list); changes; --changes) {
      const auto at = Take<uint32_t>(list), value = Take<uint32_t>(list);
      std::memcpy(code.data() + at * 4, &value, 4);
    }
    if (!known.insert(hash).second) continue;
    Put(add, hash);
    Put(add, size);
    add += code;
    ++added_shaders;
  }
  if (added_shaders) Append(shader_file, add);

  const std::string pipelines = Bytes(pipeline_file);
  const std::string_view header = list.substr(0, kPipelineHeader);
  if (!pipelines.empty() &&
      (!pipelines.starts_with(header) || (pipelines.size() - kPipelineHeader) % kPipeline))
    return {};
  known.clear();
  for (size_t at = kPipelineHeader; at < pipelines.size(); at += kPipeline) {
    std::string_view entry = std::string_view(pipelines).substr(at);
    known.insert(Take<uint64_t>(entry));
  }
  add = pipelines.empty() ? header : "";
  list.remove_prefix(kPipelineHeader);
  for (uint32_t i = 0; i < pipeline_count; ++i, list.remove_prefix(kPipeline)) {
    std::string_view entry = list.substr(0, kPipeline);
    const std::string_view whole = entry;
    if (!known.insert(Take<uint64_t>(entry)).second) continue;
    add += whole;
    ++added_pipelines;
  }
  if (added_pipelines) Append(pipeline_file, add);
  if (!added_shaders && !added_pipelines) return {};
  return std::format("Shader cache: added {} shaders and {} pipelines the game uses", added_shaders,
                     added_pipelines);
} catch (const std::exception& e) {
  return std::string("Shader cache: the known shaders were not added, ") + e.what();
}

}  // namespace onechanbara
