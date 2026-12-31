        // UTA-0298: the highlight, gathered beside the direct light. A liquid
        // keeps its own look (water.glsl); the sky room has no view to catch.
        specularOn = SPECULAR && !liquid && !skyFlat;
        specularDirection = vec3(0.0);
        softLamps = SOFT_SHADOWS;
        if (SOFT_SHADOWS) {
            // Jimenez's interleaved gradient noise: neighbours far apart.
            float turn = 6.2832 * fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715))));
            softLampTurn = vec2(cos(turn), sin(turn));
        }
        vec3 direct = charted  ? chartedLight(n, surface, worldPosition, maskChart, maskTexel)
                      : special ? specialLight(n, surface, skyFlat)
                                : clusterLight(n, surface, skyFlat, worldPosition);
        if (!skyFlat) direct += flashLight(n, worldPosition); // UTA-0470
        // SS 4.7: the probes, through the same normal the lights use, on the
        // lit side (UTA-0215).
        ProbeLattice lattice = frameProbeLattice();
        vec3 probePoint = skyFlat ? worldPosition : probePointOn(litSurface);
        vec3 indirect = skyFlat ? indirectAround(lattice, probePoint) : indirectAt(lattice, probePoint, n);
        // UTA-0338 SS 4.5: a fragment the mask does not light -- a mover, an
        // actor -- takes the sun through the probes' view of it, read where the
        // probes are. It has no cluster, and a shadow map of the movers alone.
        // UTA-0382: the sky room takes it whole, as UTA-0345 takes its lights
        // without shadow. A closed room hid the sun from its probes, and a
        // night map's moon left its scenery black.
        // UTA-0438 SS 3 decision 1: the sun lights no PF_SpecialLit surface.
        if (!charted && !special && frame.sun != NONE) {
            if (skyFlat) {
                direct += lightThrough(lights[frame.sun], worldPosition);
            } else {
                vec3 sunLit = lightAt(lights[frame.sun], worldPosition, n) * sunSeenAt(lattice, probePoint);
                if (any(greaterThan(sunLit, vec3(0.0)))) sunLit *= moverSunShadow(worldPosition, litSurface); // UTA-0339
                direct += sunLit;
                if (specularOn) gatherSpecular(lights[frame.sun], worldPosition, sunLit);
            }
        }
