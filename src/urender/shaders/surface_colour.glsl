        // UTA-0187: UT99 combines light and texture on display values, so the
        // light is taken to DISPLAY_LIGHT_POWER before it meets reflectance rho.
        // It replaced UTA-0112 SS 4.9's rho * (direct + indirect).
        // UTA-0253: a probe holds bounced light as a surface shows it, already
        // through the power, so it is added after it. Inside it, a share and an
        // albedo well under 1 were raised to the power as well, and a dark room
        // beside a lit floor got a tenth of the bounce.
        vec3 shownDirect = directAsShown(direct);
        vec3 shownIndirect = indirectAsShown(indirect, open);
        if (specularOn) {
            // UTA-0298: energy kept. The texture's colour is all the light a
            // surface returns, so a highlight moves light toward the glint and
            // adds none. `lobe` is the share of the light as shown that the
            // highlight takes: the lobe toward the lights' gathered direction
            // (specularShare), through the Fresnel term. A non-metal gives
            // that Fresnel share up and takes the lobe's, both through its
            // reflectance, so its glint wears the texture's colour. A metal
            // has no diffuse; its F0 is its colour already, and the probes'
            // light, through the same Fresnel, stands in for the room's glossy
            // reflection, so it is not black away from its highlights.
            // Measured on DM-ArchNemesis, 2026-11-06: a white glint raised to
            // the display power on its own lit a dark stone wall 6% brighter;
            // a white glint taken from the diffuse whole halved it.
            // UTA-0720: how far a grazing view turns the surface to a mirror is
            // Karis's fit of the GGX lobe summed over all directions
            // ("Physically Based Shading on Mobile", 2014). Schlick's term
            // scaled by smoothness gave a dull metal floor four times that
            // share, and washed its colour out.
            // UTA-0451: the lobe's Fresnel is this one, taken at the view once
            // rather than at each light's half vector. The view is taken here,
            // after the lights, so it is not held through their loops.
            vec3 view = normalize(frame.eye - worldPosition);
            vec3 f0 = metal ? reflectance : vec3(DIELECTRIC_F0);
            float nv = max(dot(n, view), 0.0);
            float smoothness = 1.0 - roughness;
            float glance = min(smoothness * smoothness, exp2(-9.28 * nv)) * smoothness + 0.0425 - 0.0275 * roughness;
            vec3 fresnel = mix(f0, vec3(1.0), clamp(1.04 * glance - 0.04 + 0.022 * roughness, 0.0, 1.0));
            vec3 lobe = fresnel * specularShare(n, view, roughness, direct);
            // UTA-0301: what the surface mirrors of the room, where a picture of
            // it was taken. A non-metal shows it in the room's own colours, over
            // a bounce that gives the same share up.
            // Where none was, a metal keeps the probes' light and a non-metal
            // its whole bounce.
            vec3 ray = reflect(-view, n);
            RoomMirror mirrored = roomReflection(lattice, probePoint, worldPosition, ray, roughness);
            if (SCREEN_REFLECTIONS && roughness < SCREEN_ROUGHEST && frame.screenDepth != NONE)
                mirrored = screenReflection(mirrored, worldPosition, ray, view, roughness);
            vec3 mirroredLight = mirrored.light * open;
            colour = metal ? shownDirect * lobe + fresnel * (mirroredLight + shownIndirect * (1.0 - mirrored.share))
                           : reflectance * (shownDirect * (1.0 - fresnel + lobe) + shownIndirect * (1.0 - fresnel * mirrored.share))
                                 + fresnel * mirroredLight;
        } else {
            colour = reflectance * (shownDirect + shownIndirect);
        }
        if (LIGHT_TERMS) {
            lightTerms = vec2(dot(shownDirect, LUMA), dot(shownIndirect, LUMA));
        }
        // UTA-0215: under a rippling surface, the light reaching a lit surface
        // in a water zone gathers into moving lines. The water itself is not.
        if (CAUSTICS && !liquid && zones[zone].water != 0u)
            colour += reflectance * causticLight(worldPosition, surface, frame.flameSeconds);
