// UTA-0438 SS 4.4: the direct light at a PF_SpecialLit fragment no chart
// lights -- a mover's -- from the special-lit lights alone, unshadowed, as they
// have no shadow map; then the flashlight. No cluster lists them. UTA-0546:
// each gathers its highlight, as chartedLight's and clusterLight's do.
vec3 specialLight(vec3 n, vec3 surface, bool skyFlat) {
    vec3 direct = vec3(0.0);
    for (uint k = 0u; k < frame.specialCount; ++k) {
        Light light = lights[frame.specialFirst + k];
        vec3 lit = (skyFlat ? lightThrough(light, worldPosition) : lightAt(light, worldPosition, n)) * light.flicker;
        direct += lit;
        if (specularOn) gatherSpecular(light, worldPosition, lit);
    }
    return direct + flashlightLight(n, surface, worldPosition);
}
