// SPECTRUM TUNNEL - made for MONOLITH, GPL-3.0 like the rest of it.
// A tunnel whose wall is the sound: each tile is one frequency. iChannel0 must be AUDIO.
// Kick pulls you forward, bass bends it. SHAPE: from a round tunnel to a square shaft.

vec3 pal(float x) { return .5 + .5 * cos(6.2831 * (vec3(.0, .28, .55) + x * vec3(.55, .75, .6))); }

void mainImage(out vec4 O, in vec2 F) {
    vec2 uv = (F - .5 * iResolution.xy) / iResolution.y;
    uv += vec2(sin(iTime * .5), cos(iTime * .37)) * (.10 + iBass * .10);
    float a = atan(uv.y, uv.x), r = mix(length(uv), max(abs(uv.x), abs(uv.y)), smoothstep(.2, .9, iShape));
    float z = .42 / max(r, .02);
    a += z * .10 * sin(iTime * .3) + iTime * .06;
    float depth = z + iTime * 1.6 + iKick * .35;

    float N = 28.;                                     // tiles around, mirrored left and right
    vec2 cell = vec2(a / 6.28318 * N, depth * 3.);
    vec2 id = floor(cell), f = fract(cell) - .5;
    id.x = mod(id.x, N);                               // the same tile on both sides of the seam
    float side = abs(id.x + .5 - N * .5) / (N * .5);
    float bin = pow(side, 1.6) * .55 + .015;
    float lev = texture(iChannel0, vec2(bin, .25)).x;
    lev = pow(clamp(lev * 1.25 - .15, 0., 1.), 2.2);
    float seed = fract(sin(dot(id, vec2(12.99, 78.23))) * 43758.5);
    float lit = smoothstep(seed * .95, seed * .95 + .12, lev + iKick * .18);

    float tile = smoothstep(.46, .40, max(abs(f.x), abs(f.y)));
    float core = smoothstep(.5, .0, length(f));
    vec3 c = mix(vec3(.55, .05, .75), vec3(1., .45, .08), side);
    c = mix(c, pal(seed + iTime * .03), .25);
    vec3 col = c * tile * (.07 + lit * (1.0 + core * .9));
    col += vec3(1., .8, .55) * lit * core * iHigh * .9;

    float ring = exp(-abs(fract(depth * .25 - iBeat * .5) - .5) * 26.);
    col += vec3(1., .22, .45) * ring * (.15 + iBass * .7);
    col *= smoothstep(.0, .30, r) * (1. + iBass * .5);
    float wave = texture(iChannel0, vec2(fract(a / 6.28318 + .5), .75)).x - .5;
    col += vec3(1., .75, .4) * smoothstep(.02, .0, abs(length(uv) - .11 - iBass * .05 - wave * .22)) * 1.1;
    O = vec4(col, 1.);
}
