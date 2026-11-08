// Offline authoring only: compound convex collision for a loose object, made
// with Reload Maker's concavity-cut decomposition (the algorithm Maker uses
// for ROCK's weapon colliders) instead of vanilla's single boxes.
//
// Input: a text file of triangles in NIF game units, one triangle per line as
// nine numbers (x0 y0 z0 x1 y1 z1 x2 y2 z2). Output: the hull JSON that
// nif_mcp's nif_add_collision_hulls reads, followed by nif_elric_process.
//
// Build (x64 Developer environment, from this folder):
//   cl /nologo /std:c++20 /O2 /EHsc /I collision_hulls_include
//      /I <ReloadMaker>/src /I <ROCK>/src collision_hulls.cpp
//      <ReloadMaker>/src/areas/collisions/ConcavityDecomposition.cpp
//      /Fe:<work folder>/collision_hulls.exe /Fo:<work folder>/
// collision_hulls_include maps the header path Maker's source still names to
// ROCK's current location of WeaponGapDecomposition.h.
#include "areas/collisions/ConcavityDecomposition.h"

#include <cstdio>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace cd = reloadmaker::concavity_decomposition;

int main(int argc, char** argv)
{
    if (argc < 3) {
        std::cerr << "usage: collision_hulls <triangles.txt> <hulls.json> [layer material mass]\n";
        return 2;
    }
    std::ifstream in(argv[1]);
    if (!in) {
        std::cerr << "cannot read " << argv[1] << "\n";
        return 1;
    }
    std::vector<cd::Triangle> triangles;
    std::string line;
    while (std::getline(in, line)) {
        std::istringstream row(line);
        cd::Triangle t{};
        if (row >> t[0].x >> t[0].y >> t[0].z >> t[1].x >> t[1].y >> t[1].z >> t[2].x >> t[2].y >> t[2].z) {
            triangles.push_back(t);
        }
    }
    if (triangles.empty()) {
        std::cerr << "no triangles in " << argv[1] << "\n";
        return 1;
    }
    const cd::Settings settings{};
    const auto result = cd::decompose(triangles, settings, nullptr);
    if (!result.error.empty() || result.pieces.empty()) {
        std::cerr << "decomposition failed: " << (result.error.empty() ? "no pieces" : result.error) << "\n";
        return 1;
    }
    std::ofstream out(argv[2]);
    out.precision(9);
    out << "{\n";
    // nif_add_collision_hulls merges points closer than precision (default
    // 0.25 gu); that collapses thin pieces such as a 1.4 gu display base.
    out << "  \"precision\": 0.001,\n";
    if (argc >= 6) {
        out << "  \"layer\": " << argv[3] << ",\n  \"material\": " << argv[4] << ",\n  \"mass\": " << argv[5] << ",\n";
    }
    out << "  \"source\": {\"triangles\": " << triangles.size() << ", \"concavityCuts\": " << result.concavityCuts
        << ", \"worstConcavity\": " << result.worstConcavity << ", \"budgetLimited\": " << (result.budgetLimited ? "true" : "false")
        << "},\n  \"hulls\": [\n";
    for (std::size_t h = 0; h < result.pieces.size(); ++h) {
        out << "    {\"points\": [";
        const auto& points = result.pieces[h].points;
        for (std::size_t i = 0; i < points.size(); ++i) {
            out << (i ? ", " : "") << "[" << points[i].x << ", " << points[i].y << ", " << points[i].z << "]";
        }
        out << "]}" << (h + 1 < result.pieces.size() ? "," : "") << "\n";
    }
    out << "  ]\n}\n";
    std::cout << result.pieces.size() << " hulls, " << result.concavityCuts << " cuts, worst concavity "
              << result.worstConcavity << (result.budgetLimited ? " (piece budget reached)" : "") << "\n";
    return 0;
}
