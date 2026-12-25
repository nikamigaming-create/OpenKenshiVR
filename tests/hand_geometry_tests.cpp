// SPDX-License-Identifier: GPL-3.0-or-later
#include "../src/game/rig_hand_geometry_math.hpp"
#include <cstdlib>
#include <iostream>
#include <limits>
using namespace okvr_game;

void expect(bool good, const char* message) {
    if (!good) {
        std::cerr << message << '\n';
        std::exit(1);
    }
}

int main() {
    HandPositionLayout layout;
    expect(checkedHandPositionLayout(10, 200, 3, 4, 20, 4, 12, layout),
        "Valid nonzero native base vertex rejected");
    expect(layout.readOffset == 60 && layout.readBytes == 80,
        "Native start/stride multiplication is wrong");
    expect(!checkedHandPositionLayout(10, 200, 3, 8, 20, 4, 12, layout),
        "Vertex range beyond buffer accepted");
    expect(!checkedHandPositionLayout(size_t(-1), size_t(-1), size_t(-1), 2, 20, 4, 12, layout),
        "Overflowing base vertex accepted");
    expect(!checkedHandPositionLayout(10, 200, 3, 4, 20, 12, 12, layout),
        "Position element crosses the native stride");
    expect(!checkedHandPositionLayout(10, 200, 3, 4, 20, 4, 16, layout),
        "Unknown position encoding accepted");
    expect(!checkedHandPositionLayout(100001, 1200012, 0, 100001, 12, 0, 12, layout),
        "Unbounded position copy accepted");
    std::vector<unsigned char> copied(80, 0xcc);
    for (unsigned i = 0; i < 4; ++i) {
        const float point[] = {float(i), float(i + 1), -float(i)};
        memcpy(&copied[i * 20 + 4], point, 12);
    }
    std::vector<HandGeometryPoint> decoded;
    expect(decodeHandPositions(copied, layout, decoded) && decoded.size() == 4
            && decoded[3].xyz[0] == 3 && decoded[3].xyz[2] == -3,
        "Padded FLOAT3 extraction is wrong");
    const float nan = std::numeric_limits<float>::quiet_NaN();
    memcpy(&copied[4], &nan, 4);
    expect(!decodeHandPositions(copied, layout, decoded) && decoded[3].xyz[0] == 3,
        "Nonfinite extraction published partial results");
    copied.resize(79);
    expect(!decodeHandPositions(copied, layout, decoded), "Truncated locked copy accepted");
    HandGeometryPoint raw[] = {
        {{0, 0, 0}}, {{1, 0, 0}}, {{1, 1, 0}}, {{5, 0, 0}}, {{6, 0, 0}}, {{5, 1, 0}}, {{0, 1, 0}}};
    std::vector<HandGeometryPoint> points(raw, raw + 7);
    std::vector<HandGeometryWeight> weights(7);
    for (unsigned i = 0; i < 7; ++i)
        expect(
            addHandGeometryWeight(weights[i], i == 6 ? .5f : 1.f, i < 3 || i == 6 ? 0 : 1, false),
            "Native hand weight rejected");
    expect(
        addHandGeometryWeight(weights[6], .5f, 0, true), "Wrist/forearm blended weight rejected");
    const unsigned triangles[] = {0, 1, 2, 0, 2, 6, 3, 4, 5};
    std::vector<unsigned> indices(triangles, triangles + 9);
    HandGeometrySummary left, right;
    expect(summarizeHandGeometry(points, weights, indices, 0, left),
        "Left native hand summary failed");
    expect(left.selected == 4 && left.forearmBlended == 1 && left.weightBands[1] == 4
            && left.weightBands[3] == 3,
        "Wrist blend or weight bands were severed");
    expect(left.triangles == 2 && left.components == 1 && left.boundaryEdges == 4
            && left.nonmanifoldEdges == 0,
        "Indexed quad topology is wrong");
    expect(left.minimum[0] == 0 && left.maximum[0] == 1 && left.maximum[1] == 1,
        "Left bounds included unrelated right geometry");
    size_t sliced = 0;
    for (unsigned i = 0; i < 8; ++i)
        sliced += left.sliceVertices[i];
    expect(sliced == left.selected, "Slice counts lost native hand vertices");
    expect(summarizeHandGeometry(points, weights, indices, 1, right) && right.selected == 3
            && right.triangles == 1 && right.minimum[0] == 5,
        "Right-hand weights were mirrored or mixed with left");
    indices.push_back(0);
    indices.push_back(2);
    indices.push_back(1);
    expect(summarizeHandGeometry(points, weights, indices, 0, left) && left.nonmanifoldEdges == 1,
        "Nonmanifold native edges were hidden");
    indices.resize(9);
    for (unsigned i = 0; i < 3; ++i) {
        points.push_back(points[i]);
        weights.push_back(weights[i]);
        indices.push_back(7 + i);
    }
    expect(summarizeHandGeometry(points, weights, indices, 0, left) && left.seamDuplicates == 3
            && left.components == 2,
        "Coincident UV seam vertices were silently welded");
    indices[0] = 100;
    expect(!summarizeHandGeometry(points, weights, indices, 0, left),
        "Out-of-range native index accepted");
    indices[0] = 0;
    weights[0].total = 0;
    expect(!summarizeHandGeometry(points, weights, indices, 0, left),
        "Unassigned skin vertex accepted");
    HandGeometryWeight invalid;
    expect(!addHandGeometryWeight(invalid, nan, 0, false)
            && !addHandGeometryWeight(invalid, -1, 0, false),
        "Invalid weights accepted");
    std::cout << "Hand geometry measurements passed\n";
    return 0;
}
