    // Current minus previous, in the target's UV units: +x right, +y down.
    vec2 velocity = WRITES_VELOCITY ? (currentClip.xy / currentClip.w - previousClip.xy / previousClip.w) * 0.5 : vec2(0.0);
