    outEmission = LIGHT_TERMS ? vec4(lightTerms, 0.0, 1.0) : vec4(emitted, 1.0);

    // UTA-0015 SS 4.3: the fog between the eye and this surface.
    // A translucent surface takes the transmittance only: what is behind it
    // already carries the in-scattering. Below the fog's tier the volume is one
    // texel of no fog.
    float viewDepth = (frame.view * vec4(worldPosition, 1.0)).z;
    // UTA-0299: a mirrored view has no fog volume of its own, so it reads the
    // main view's nearest slice, which holds next to none.
    vec4 fogged = textureLod(fogVolume, fogVolumeAt(gl_FragCoord.xy / frame.viewportSize, frame.mirrorView != 0u ? FOG_NEAR : viewDepth), 0.0);
    // UTA-0215 SS 4.3: under water, far things in the water fade out, and the
    // output stage's mix then shows them as the water's colour; what is seen
    // through its surface does not fade. This comes before the fog adds its
    // light, which the fog pass has faded itself.
    colour *= zones[zone].water != 0u ? waterKept(viewDepth, frame.cameraUnderwater) : 1.0;
    colour = translucent ? colour * fogged.a : colour * fogged.a + fogged.rgb;

    // UTA-0337 part 3: in a zone open to the sky, a far surface gives way to
    // the sky's colour near the horizon, so a map's outer walls fade into the
    // sky rather than standing as a box. A sky window is the sky already.
    // UTA-0352: a surface nearer than outdoorHazeStart takes none, so it reads
    // neither the probes nor the sky ring. Read for every such pixel, they
    // cost up to 3 ms a view at 4K High (DM-Siberia][ 1.4 to 3.1, 2026-10-24).
    float haze = 0.0;
    if (zones[zone].sky != 0u && frame.outdoorHazeDepth > 0.0 && frame.cameraUnderwater == 0u && (draw.polyFlags & PF_FAKE_BACKDROP) == 0u
        && (frame.skyTexture != NONE || frame.paintedSky != 0u))
        haze = outdoorHaze(distance(frame.eye, worldPosition));
    if (haze > 0.0) {
        // UTA-0387 SS 4.3: only as far as the sky is seen here, so a room
        // sealed from it draws none. Open ground sees half its directions.
        // Read on the side the eye is on, as the reflection is.
        float skyOpen = skyOpenAt(frameProbeLattice(), probePointOn(surface));
        float hazed = haze * min(1.0, skyOpen / OPEN_SKY_SHARE);
        vec3 behind = translucent ? vec3(0.0) : horizonSkyAt(normalize(worldPosition - frame.eye));
        colour = mix(colour, behind, hazed);
    }
