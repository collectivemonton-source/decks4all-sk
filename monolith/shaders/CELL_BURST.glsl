// CELL BURST - made for MONOLITH, GPL-3.0 like the rest of it.
// Living cells with lit membranes, mirrored like a kaleidoscope. Kick: they burst apart.
// Bass: they swell. SHAPE: how many mirrors.

vec2 h2(vec2 p) { return fract(sin(vec2(dot(p, vec2(127.1, 311.7)), dot(p, vec2(269.5, 183.3)))) * 43758.5453); }

void mainImage(out vec4 O, in vec2 F) {
    vec2 uv = (F - .5 * iResolution.xy) / iResolution.y;
    float n = floor(mix(1., 9., iShape)), r = length(uv);
    if (n > 1.) {
        float s = 6.28318 / n, a = atan(uv.y, uv.x) + iTime * .08;
        a = abs(mod(a, s) - s * .5); uv = r * vec2(cos(a), sin(a));
    }
    uv *= 1. - iKick * .16 * smoothstep(.9, .0, r);
    vec3 col = vec3(0.);
    for (int L = 0; L < 3; L++) {
        float fl = float(L), sc = 3.2 + fl * 2.6;
        vec2 p = uv * sc + vec2(iTime * (.25 - fl * .07), iTime * .18 + fl * 7.3);
        vec2 g = floor(p), f = fract(p), mr = vec2(0.), mg = vec2(0.); float d1 = 9.;
        for (int y = -1; y <= 1; y++) for (int x = -1; x <= 1; x++) {
            vec2 b = vec2(x, y), o = h2(g + b);
            o = .5 + (.36 + iKick * .12) * sin(iTime * (.8 + fl * .3) + 6.28318 * o);
            vec2 q = b + o - f; float d = dot(q, q);
            if (d < d1) { d1 = d; mr = q; mg = b; }
        }
        float e = 9.;                                  // distance to the wall between two cells
        for (int y = -2; y <= 2; y++) for (int x = -2; x <= 2; x++) {
            vec2 b = mg + vec2(x, y), o = h2(g + b);
            o = .5 + (.36 + iKick * .12) * sin(iTime * (.8 + fl * .3) + 6.28318 * o);
            vec2 q = b + o - f;
            if (dot(mr - q, mr - q) > 1e-5) e = min(e, dot(.5 * (mr + q), normalize(q - mr)));
        }
        float id = h2(g + mg).x;
        vec3 c = mix(vec3(.60, .06, .85), vec3(1., .38, .10), fract(id + fl * .3 + iTime * .02));
        float wall = exp(-e * (24. - iBass * 12.));
        float core = smoothstep(.10 + iBass * .16, .0, sqrt(d1) - .04) * step(.45, id);
        col += (c * wall * (.75 + iKick * 1.1) + mix(c, vec3(1., .9, .7), .6) * core * (.35 + iMid * .7 + iHigh * .6)
              + c * .10 * (1. - smoothstep(.0, .7, sqrt(d1)))) / (1. + fl * .85);
    }
    col *= 1.15 - r * .5;
    O = vec4(col, 1.);
}
