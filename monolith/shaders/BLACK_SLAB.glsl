// BLACK SLAB - made for MONOLITH, GPL-3.0 like the rest of it.
// A black monolith standing on a lit floor. Kick: rings run out over the floor.
// Bass: the glow behind it. Highs: sparks on its edges. SHAPE: from one slab to a corridor of them.

mat2 rot(float a) { float c = cos(a), s = sin(a); return mat2(c, -s, s, c); }
float box(vec3 p, vec3 b) { vec3 q = abs(p) - b; return length(max(q, 0.)) + min(max(q.x, max(q.y, q.z)), 0.); }

vec3 slabCell(vec3 p) {
    float gap = mix(60., 5.5, smoothstep(.25, .9, iShape));
    p.z = p.z - gap * clamp(round(p.z / gap), -6., 0.);
    p.xz *= rot(sin(iTime * .23) * .5);
    return p;
}
float slab(vec3 p) { return box(slabCell(p) - vec3(0., 1.9 + iKick * .12, 0.), vec3(.85, 1.9, .16)) - .015; }
float map(vec3 p) { return min(p.y, slab(p)); }

vec3 heat(float x) {                       // violet, magenta, orange, white
    x = clamp(x, 0., 1.);
    return mix(mix(vec3(.10, .01, .25), vec3(.85, .05, .55), smoothstep(0., .45, x)),
               mix(vec3(1., .42, .06), vec3(1., .93, .75), smoothstep(.75, 1., x)), smoothstep(.4, .8, x));
}
vec3 sky(vec3 d) {
    float r = length(d.xy - vec2(0., .22));
    float g = exp(-r * (4.2 - iBass * 2.2));
    float bands = .5 + .5 * sin(d.y * 90. - iTime * 2.);
    return heat(g * 1.15) * g * (1. + iBass) + vec3(.02, .0, .05) + heat(.35) * bands * .05 * exp(-abs(d.y) * 6.);
}

void mainImage(out vec4 O, in vec2 F) {
    vec2 uv = (F - .5 * iResolution.xy) / iResolution.y;
    vec3 ro = vec3(sin(iTime * .17) * 1.6, 1.25, 7.2 - iKick * .35);
    vec3 fw = normalize(vec3(0., 1.75, 0.) - ro), rt = normalize(cross(fw, vec3(0., 1., 0.))), up = cross(rt, fw);
    vec3 rd = normalize(fw * 1.35 + rt * uv.x + up * uv.y);

    vec3 col = vec3(0.); float gain = 1.;
    for (int bounce = 0; bounce < 2; bounce++) {
        float t = .02, near = 9.; bool hit = false;
        for (int i = 0; i < 80; i++) {
            vec3 p = ro + rd * t; float d = map(p);
            near = min(near, slab(p));
            if (d < .002 * t) { hit = true; break; }
            t += d; if (t > 45.) break;
        }
        bool onSlab = hit && slab(ro + rd * t) < (ro + rd * t).y;
        if (!onSlab) col += gain * heat(.75 + iHigh * .3) * exp(-near * (26. - iBass * 14.)) * (.30 + iHigh * .9);
        if (!hit) { col += gain * sky(rd); break; }
        vec3 p = ro + rd * t;
        if (onSlab) {                       // the slab: black, only its rim takes light
            vec3 q = abs(slabCell(p) - vec3(0., 1.9 + iKick * .12, 0.));
            float e = max(smoothstep(.80, .865, q.x) , smoothstep(1.84, 1.91, q.y));
            col += gain * heat(.62) * e * (.35 + iKick * 1.2);
            break;
        }
        float r = length(p.xz), ring = 0.;  // the floor: a grid, and rings on the kick
        for (int k = 0; k < 3; k++) { float a = fract(iBeat / 3. + float(k) / 3.) * 14.; ring += exp(-abs(r - a) * 5.) * exp(-a * .22); }
        vec2 g = abs(fract(p.xz * .8 + vec2(0., iTime * .5)) - .5);
        float line = smoothstep(.035, .0, .5 - max(g.x, g.y)) * exp(-r * .16);
        col += gain * (heat(.55) * line * (.35 + iBass * .8) + heat(.72) * ring * (.25 + iBass * 1.1));
        gain *= .45 * exp(-t * .02);
        ro = p + vec3(0., .02, 0.); rd = reflect(rd, vec3(0., 1., 0.)); rd.x += sin(p.z * 9. + iTime * 3.) * .015;
    }
    O = vec4(pow(col / (1. + col * .35), vec3(.85)), 1.);
}
