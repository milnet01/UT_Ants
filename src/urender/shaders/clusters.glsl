// Which cluster a point is in -- UTA-0014 SS 4.6. Moved out of scene.frag by
// UTA-0015, whose fog pass finds a froxel's lights the same way.
//
// THE INCLUDER DECLARES `frame`; scene_bindings.glsl does.

#ifndef UTA_CLUSTERS_GLSL
#define UTA_CLUSTERS_GLSL

// The same slicing Clusters.cpp builds the boxes with: gpu::CLUSTER_GRID's
// tiles across and down, and its depth slices exponential in z. `pixel` is in
// the drawn region.
uint clusterOf(vec2 pixel, float viewZ) {
    uvec3 grid = frame.clusterGrid;
    uint x = min(uint(pixel.x * float(grid.x) / frame.viewportSize.x), grid.x - 1u);
    uint y = min(uint(pixel.y * float(grid.y) / frame.viewportSize.y), grid.y - 1u);
    float slice = floor(log(max(viewZ, frame.nearPlane)) * frame.clusterDepthScale - frame.clusterDepthBias);
    uint z = uint(clamp(slice, 0.0, float(grid.z - 1u)));
    return x + y * grid.x + z * grid.x * grid.y;
}

// UTA-0586: past every cluster's list, two words a cluster, written by
// cluster.comp: bit k is set where the light in slot k scatters into the fog,
// having shadow faces or being the flashlight (UTA-0015 SS 6). fog_scatter.comp
// walks those alone, rather than loading every light in the list to skip most.
uint clusterScatterWord(uint cluster, uint word) {
    uvec3 grid = frame.clusterGrid;
    return grid.x * grid.y * grid.z * CLUSTER_CAPACITY + cluster * 2u + word;
}

#endif
