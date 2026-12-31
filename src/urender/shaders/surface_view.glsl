// UTA-0185: the probe point half a spacing off the surface, on the side
// `side` faces. UT99 builds on the grid, so walls and floors often lie on a
// lattice plane, where the blend gives the probes inside the room no weight and
// only the probes on the plane count -- which sit on the surface itself and are
// often not probes at all. Such a wall got no indirect light in stepped patches.
vec3 probePointOn(vec3 side) {
    return worldPosition + side * (0.5 * float(frame.probeSpacing));
}
