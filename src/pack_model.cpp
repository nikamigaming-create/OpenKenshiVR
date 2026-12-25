// SPDX-License-Identifier: GPL-3.0-or-later
#include "pack_model.hpp"
#include <algorithm>
#include <cctype>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <unordered_map>

namespace okvr {
namespace {
struct Invalid {};

struct Stream {
    const uint8_t* data;
    size_t size;

    Stream take(size_t bytes) {
        if (bytes > size)
            throw Invalid{};
        Stream span{data, bytes};
        data += bytes;
        size -= bytes;
        return span;
    }

    template <class T>
    T read() {
        T value;
        std::memcpy(&value, take(sizeof(value)).data, sizeof(value));
        return value;
    }

    uint16_t tag() const {
        if (!size)
            return 0;
        auto copy = *this;
        return copy.read<uint16_t>();
    }

    std::string line() {
        size_t length = 0;
        while (length < size && length < 512 && data[length] != '\n')
            ++length;
        if (length == size || length == 512)
            throw Invalid{};
        return std::string(reinterpret_cast<const char*>(take(length + 1).data), length);
    }

    void header(uint16_t expected) {
        if (read<uint16_t>() != expected || read<uint32_t>() < 6)
            throw Invalid{};
    }

    Stream chunk(uint16_t expected) {
        if (read<uint16_t>() != expected)
            throw Invalid{};
        const auto n = read<uint32_t>();
        if (n < 6)
            throw Invalid{};
        return take(n - 6);
    }
};

// Chunk and element numbers of Ogre's .mesh format.
enum MeshChunk : uint16_t {
    FileHeader = 0x1000,
    MeshBody = 0x3000,
    Submesh = 0x4000,
    SubmeshOperation = 0x4010,
    SubmeshBoneAssignment = 0x4100,
    SubmeshTextureAlias = 0x4200,
    Geometry = 0x5000,
    VertexDeclaration = 0x5100,
    VertexElement = 0x5110,
    VertexBuffer = 0x5200,
    VertexBufferData = 0x5210
};

constexpr unsigned maxSharedVertices = 100000, maxTriangleVertices = 60000;

// Where one attribute lives: a buffer binding and the offset in its rows.
struct Attribute {
    int binding = -1, offset = 0;
};

struct Declaration {
    Attribute position, uv;
};

Declaration readDeclaration(Stream s) {
    constexpr uint16_t positionSemantic = 1, uvSemantic = 7, float2 = 1, float3 = 2;
    Declaration out;
    while (s.size) {
        Stream element = s.chunk(VertexElement);
        const auto binding = element.read<uint16_t>(), type = element.read<uint16_t>(),
                   semantic = element.read<uint16_t>();
        const auto offset = element.read<uint16_t>(), index = element.read<uint16_t>();
        if (semantic == positionSemantic && type == float3)
            out.position = {binding, offset};
        if (semantic == uvSemantic && type == float2 && !index)
            out.uv = {binding, offset};
    }
    return out;
}

void readPositions(Stream rows, unsigned stride, int offset, ItemShape& points) {
    for (auto& p : points) {
        Stream row = rows.take(stride);
        row.take(offset);
        static_cast<Vec3&>(p) = row.read<Vec3>();
        for (float value : {p.x, p.y, p.z})
            if (!(std::abs(value) < 1.e5f))
                throw Invalid{};
    }
}

void readUvs(Stream rows, unsigned stride, int offset, ItemShape& points) {
    for (auto& p : points) {
        Stream row = rows.take(stride);
        row.take(offset);
        p.u = row.read<float>();
        p.v = row.read<float>();
        p.textured = std::abs(p.u) < 4096 && std::abs(p.v) < 4096;
        if (!p.textured)
            throw Invalid{};
    }
}

ItemShape vertices(Stream s) {
    const auto count = s.read<uint32_t>();
    if (!count || count > maxSharedVertices)
        throw Invalid{};
    const auto declared = readDeclaration(s.chunk(VertexDeclaration));
    ItemShape points(count);
    bool havePositions = false;
    while (s.size) {
        Stream buffer = s.chunk(VertexBuffer);
        const int binding = buffer.read<uint16_t>();
        const unsigned stride = buffer.read<uint16_t>();
        const bool positions = binding == declared.position.binding,
                   uvs = binding == declared.uv.binding;
        if (!positions && !uvs)
            continue;
        const Stream rows = buffer.chunk(VertexBufferData);
        if (positions)
            readPositions(rows, stride, declared.position.offset, points);
        if (uvs)
            readUvs(rows, stride, declared.uv.offset, points);
        havePositions = havePositions || positions;
    }
    if (!havePositions)
        throw Invalid{};
    return points;
}

void appendIndexed(Stream indices, bool wide, const ItemShape& points, ItemShape& out) {
    while (indices.size) {
        const unsigned index = wide ? indices.read<uint32_t>() : indices.read<uint16_t>();
        if (index >= points.size())
            throw Invalid{};
        out.push_back(points[index]);
    }
}

// Appends one submesh's triangles, which index their own vertices or those
// shared by the whole mesh.
void readSubmesh(Stream& s, const ItemShape& shared, ItemShape& out) {
    constexpr uint16_t triangleList = 4;
    s.header(Submesh);
    s.line(); // material name
    const bool useShared = s.read<uint8_t>() != 0;
    const auto count = s.read<uint32_t>();
    const bool wide = s.read<uint8_t>() != 0;
    if (!count || count % 3 || count > maxTriangleVertices - out.size())
        throw Invalid{};
    const Stream indices = s.take(count * (wide ? 4u : 2u));
    if (useShared)
        appendIndexed(indices, wide, shared, out);
    else
        appendIndexed(indices, wide, vertices(s.chunk(Geometry)), out);
    for (auto type = s.tag();
        type == SubmeshOperation || type == SubmeshBoneAssignment || type == SubmeshTextureAlias;
        type = s.tag()) {
        Stream part = s.chunk(type);
        if (type == SubmeshOperation && part.read<uint16_t>() != triangleList)
            throw Invalid{};
    }
}

ItemShape triangles(Stream s) {
    if (s.read<uint16_t>() != FileHeader)
        return {};
    const auto version = s.line();
    if (version != "[MeshSerializer_v1.8]" && version != "[MeshSerializer_v1.100]")
        return {};
    // Older writers undercount the two container lengths. Their geometry
    // and buffer chunks still have exact, independently checked sizes.
    s.header(MeshBody);
    s.take(1);
    ItemShape shared, result;
    if (s.tag() == Geometry)
        shared = vertices(s.chunk(Geometry));
    while (s.tag() == Submesh)
        readSubmesh(s, shared, result);
    return result;
}

namespace fs = std::filesystem;

// Only relative names below data/ and mods/ are ever opened.
bool insideGameFolders(const std::string& name) {
    return (name.compare(0, 5, "data/") == 0 || name.compare(0, 5, "mods/") == 0)
        && name.find(':') == std::string::npos && name.find("..") == std::string::npos;
}

std::string lowerCase(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(),
        [](unsigned char c) { return char(std::tolower(c)); });
    return text;
}

// The isolated installation mounts individual data subdirectories (not the
// data directory itself) as junctions to the owned assets. Resolve the file
// and refuse one which leaves its own mount. Empty if there is none.
fs::path resolveInMount(const fs::path& path) {
    std::error_code error;
    auto component = path.begin();
    fs::path mount = *component++;
    if (component == path.end())
        return {};
    mount /= *component++;
    if (component == path.end())
        return {};
    const auto root = fs::weakly_canonical(mount, error);
    if (error || root.empty())
        return {};
    const auto resolved = fs::weakly_canonical(path, error);
    if (error || !fs::is_regular_file(resolved, error))
        return {};
    const auto relative = resolved.lexically_relative(root);
    return relative.empty() || *relative.begin() == ".." ? fs::path{} : resolved;
}

// Opened at its end, so tellg gives the size.
std::ifstream openAsset(std::string name, const char* extension) {
    std::replace(name.begin(), name.end(), '\\', '/');
    if (name.compare(0, 2, "./") == 0)
        name.erase(0, 2);
    if (!insideGameFolders(name))
        return {};
    fs::path path = fs::u8path(name);
    if (lowerCase(path.extension().string()) != extension)
        return {};
    std::error_code error;
    // Some armour records keep a historical "new" folder in the model name.
    if (!fs::exists(path, error) && path.parent_path().filename() == "new")
        path = path.parent_path().parent_path() / path.filename();
    const auto resolved = resolveInMount(path);
    if (resolved.empty())
        return {};
    return std::ifstream(resolved, std::ios::binary | std::ios::ate);
}

ItemShape load(const std::string& model) {
    auto file = openAsset(model, ".mesh");
    const auto n = file.tellg();
    constexpr std::streamoff largestFile = 8 * 1024 * 1024;
    if (n <= 0 || n > largestFile)
        return {};
    std::vector<uint8_t> bytes(static_cast<size_t>(n));
    file.seekg(0);
    if (!file.read(reinterpret_cast<char*>(bytes.data()), n))
        return {};
    return readItemShape(bytes);
}

// The meshes of recently packed items, read from disk once.
class ShapeCache {
    using Shape = std::shared_ptr<const ItemShape>;

    struct Entry {
        Shape shape;
        uint64_t lastUsed;
    };

    static constexpr size_t retained = 256;
    std::mutex mutex_;
    std::unordered_map<std::string, Entry> entries_;
    uint64_t uses_ = 0;

    Shape find(const std::string& model) {
        const std::lock_guard<std::mutex> lock(mutex_);
        const auto found = entries_.find(model);
        if (found == entries_.end())
            return {};
        found->second.lastUsed = ++uses_;
        return found->second.shape;
    }

    Shape keep(const std::string& model, Shape shape) {
        const std::lock_guard<std::mutex> lock(mutex_);
        if (entries_.size() >= retained)
            entries_.erase(std::min_element(
                entries_.begin(), entries_.end(), [](const auto& a, const auto& b) {
                    return a.second.lastUsed < b.second.lastUsed;
                }));
        return entries_.insert({model, {std::move(shape), ++uses_}}).first->second.shape;
    }

public:
    static ShapeCache& instance() {
        static ShapeCache cache;
        return cache;
    }

    // Reads outside the lock, so that other files can be read meanwhile.
    Shape get(const std::string& model) {
        if (auto shape = find(model))
            return shape;
        ItemShape points;
        try {
            points = load(model);
        } catch (const std::exception&) {} // use a physical proxy
        return keep(model, std::make_shared<ItemShape>(std::move(points)));
    }
};

struct TextureHeader {
    unsigned width, height, levels, dxt;
};

constexpr size_t textureHeaderBytes = 128;

// Accepts block-compressed 2D textures only. The dxt number is zero for
// anything else.
TextureHeader readTextureHeader(Stream s) {
    constexpr uint32_t magic = 0x20534444, headerSize = 124, formatSize = 32, hasFourCC = 4;
    constexpr uint32_t dxt1 = 0x31545844, dxt3 = 0x33545844, dxt5 = 0x35545844;
    if (s.read<uint32_t>() != magic || s.read<uint32_t>() != headerSize)
        return {};
    s.take(4);
    const unsigned height = s.read<uint32_t>(), width = s.read<uint32_t>();
    s.take(8);
    const unsigned levels = std::max(1u, s.read<uint32_t>());
    if (!width || !height || width > 8192 || height > 8192 || levels > 14)
        return {};
    s.take(44);
    if (s.read<uint32_t>() != formatSize || !(s.read<uint32_t>() & hasFourCC))
        return {};
    const auto format = s.read<uint32_t>();
    if (format != dxt1 && format != dxt3 && format != dxt5)
        return {};
    s.take(24);
    const bool cubeOrVolume = s.read<uint32_t>() != 0;
    return {width, height, levels, cubeOrVolume ? 0 : (format >> 24) - '0'};
}

// Skip the large source mips, retaining compressed blocks only. Unsupported
// or truncated chains use the procedural finish. The source reads the next
// bytes into a buffer, or passes over them without one.
template <class Source>
ItemTexture readMips(const TextureHeader& header, Source&& source) {
    ItemTexture result;
    result.dxt = header.dxt;
    if (!header.dxt)
        return {};
    unsigned w = header.width, h = header.height;
    for (unsigned i = 0; i < header.levels; ++i) {
        const unsigned pitch = ((w + 3) / 4) * (header.dxt == 1 ? 8 : 16);
        const unsigned size = pitch * ((h + 3) / 4);
        if (w <= ItemTexture::maxSize && h <= ItemTexture::maxSize) {
            ItemTexture::Level level{w, h, pitch, std::vector<uint8_t>(size)};
            if (!source(level.blocks.data(), size))
                return {};
            result.mips.push_back(std::move(level));
        } else
            source(nullptr, size);
        if (w == 1 && h == 1)
            break;
        w = std::max(1u, w / 2);
        h = std::max(1u, h / 2);
    }
    return result;
}
} // namespace

ItemTexture readItemTexture(const std::vector<uint8_t>& bytes) {
    try {
        Stream blocks{bytes.data(), bytes.size()};
        const auto header = readTextureHeader(blocks.take(textureHeaderBytes));
        return readMips(header, [&](uint8_t* to, size_t size) {
            const auto from = blocks.take(size).data;
            if (to)
                std::memcpy(to, from, size);
            return true;
        });
    } catch (const Invalid&) {
        return {};
    }
}

ItemTexture itemTexture(const std::string& diffuse) {
    constexpr std::streamoff largestFile = 100 * 1024 * 1024;
    try {
        auto file = openAsset(diffuse, ".dds");
        if (!file || file.tellg() > largestFile)
            return {};
        uint8_t header[textureHeaderBytes];
        file.seekg(0);
        if (!file.read(reinterpret_cast<char*>(header), sizeof(header)))
            return {};
        return readMips(readTextureHeader({header, sizeof(header)}), [&](uint8_t* to, size_t size) {
            if (to)
                file.read(reinterpret_cast<char*>(to), size);
            else
                file.seekg(size, std::ios::cur);
            return bool(file);
        });
    } catch (const Invalid&) {
    } catch (const std::exception&) {}
    return {};
}

ItemShape readItemShape(const std::vector<uint8_t>& bytes) {
    try {
        return triangles({bytes.data(), bytes.size()});
    } catch (const Invalid&) {
        return {};
    }
}

std::shared_ptr<const ItemShape> itemShape(const std::string& model) {
    return ShapeCache::instance().get(model);
}
} // namespace okvr
