// PLASMA SEA - made for MONOLITH, GPL-3.0 like the rest of it.
// Ink folded into itself. Bass opens the folds, kick sends a shock through them,
// highs light the crests. SHAPE: from slow liquid to torn strips.

float hash(vec2 p) { p = fract(p * vec2(234.34, 435.345)); p += dot(p, p + 34.23); return fract(p.x * p.y); }
float noise(vec2 p) {
    vec2 i = floor(p), f = fract(p); f = f * f * f * (f * (f * 6. - 15.) + 10.);
    return mix(mix(hash(i), hash(i + vec2(1, 0)), f.x), mix(hash(i + vec2(0, 1)), hash(i + vec2(1, 1)), f.x), f.y);
}
float fbm(vec2 p) { float v = 0., a = .5; for (int i = 0; i < 5; i++) { v += a * noise(p); p = mat2(.8, -.6, .6, .8) * p * 2.02 + 3.1; a *= .5; } return v; }

void mainImage(out vec4 O, in vec2 F) {
    vec2 uv = (F - .5 * iResolution.xy) / iResolution.y;
    float r = length(uv), t = iTime * .22;
    uv += normalize(uv + 1e-4) * sin(r * 22. - iKick * 9.) * iKick * .035;
    uv.y += (hash(vec2(floor(uv.y * 60.), floor(iBeat))) - .5) * smoothstep(.6, 1., iShape) * (.05 + iKick * .25);
    vec2 p = uv * mix(1.6, 3.4, iShape);
    vec2 q = vec2(fbm(p + t), fbm(p + vec2(5.2, 1.3) - t * .8));
    vec2 s = vec2(fbm(p + (2.2 + iBass * 2.6) * q + vec2(1.7, 9.2) + t * .6), fbm(p + (2.2 + iBass * 2.6) * q + vec2(8.3, 2.8) - t * .5));
    float f = fbm(p + 2.6 * s);

    vec3 col = mix(vec3(.03, .0, .09), vec3(.42, .03, .62), smoothstep(.15, .6, f));
    col = mix(col, vec3(.96, .10, .42), smoothstep(.35, .95, length(q)));
    col = mix(col, vec3(1., .52, .08), smoothstep(.42, .78, s.x) * (.65 + iBass * .5));
    float crest = pow(smoothstep(.45, .85, f * f * 1.4 + s.y * .45), 2.);
    col += vec3(1., .85, .6) * crest * (.22 + iHigh * .8 + iKick * .3);
    float iso = abs(fract(f * 9. - t * 2.) - .5);
    col *= .55 + .75 * smoothstep(.0, .22, iso);
    col *= (.7 + iBass * .55) * (1.15 - r * .55);
    O = vec4(col, 1.);
}
