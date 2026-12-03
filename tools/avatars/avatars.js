// Altheon living avatars: original designs, one per character + 3 extra skins.
// avatarSVG(skin, st, color) -> SVG string (viewBox 240x240, round).
// st = { t: seconds, blink: 0 open .. 1 closed, mouth: 0 .. 1, glow: 0..1 }
(function (root) {
  const K = (n) => Math.round(n * 100) / 100;
  const clamp = (x, a, b) => Math.max(a, Math.min(b, x));
  function wrap(id, bg, body, ring) {
    return `<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 240 240" width="240" height="240">
<defs><clipPath id="${id}c"><circle cx="120" cy="120" r="118"/></clipPath>${bg.defs || ''}</defs>
<g clip-path="url(#${id}c)">${bg.svg}${body}</g>
<circle cx="120" cy="120" r="117" fill="none" stroke="${ring}" stroke-opacity=".55" stroke-width="2.5"/></svg>`;
  }
  function rgba(hex, a) { const n = parseInt(hex.slice(1), 16); return `rgba(${n >> 16},${(n >> 8) & 255},${n & 255},${a})`; }

  // ── ALTHEON · "Sentinel": obsidian helm, one visor of cold blue light, orbiting halo shards
  function altheon(st) {
    const g = 0.75 + 0.25 * st.glow, b = 1 - st.blink, m = st.mouth, t = st.t;
    const visH = K(2 + 9 * b);
    let halo = '';
    for (let i = 0; i < 3; i++) {
      const a0 = t * 22 + i * 120;
      halo += `<path d="M ${arc(120, 112, 98, a0, a0 + 62)}" stroke="#3d7bff" stroke-opacity="${K(.35 + .25 * g)}" stroke-width="3" fill="none" stroke-linecap="round"/>`;
    }
    let bars = '';
    for (let i = -3; i <= 3; i++) {
      const h = K(3 + 18 * m * (1 - Math.abs(i) / 4.2) * (0.75 + 0.25 * Math.sin(t * 19 + i * 1.7)));
      bars += `<rect x="${117 + i * 7}" y="${K(176 - h / 2)}" width="4" height="${h}" rx="2" fill="#9cc2ff" opacity="${K(.35 + .65 * Math.min(1, m * 2 + .15))}"/>`;
    }
    const defs = `<radialGradient id="ub" cx="50%" cy="42%" r="70%"><stop offset="0" stop-color="#16213a"/><stop offset="1" stop-color="#05070c"/></radialGradient>
<linearGradient id="uh" x1="0" y1="0" x2="1" y2="1"><stop offset="0" stop-color="#5d6f8f"/><stop offset=".45" stop-color="#232c3d"/><stop offset="1" stop-color="#0b0f17"/></linearGradient>
<linearGradient id="uh2" x1="1" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#8ea2c4" stop-opacity=".55"/><stop offset=".5" stop-color="#2a3446" stop-opacity="0"/></linearGradient>
<filter id="uglow" x="-50%" y="-200%" width="200%" height="500%"><feGaussianBlur stdDeviation="5"/></filter>`;
    const helm = `
<path d="M120 26 L172 58 L184 112 L170 172 L140 208 L120 214 L100 208 L70 172 L56 112 L68 58 Z" fill="url(#uh)"/>
<path d="M120 26 L172 58 L184 112 L170 172 L140 208 L120 214 L100 208 L70 172 L56 112 L68 58 Z" fill="url(#uh2)"/>
<path d="M120 26 L120 92 M68 58 L96 96 M172 58 L144 96 M56 112 L82 132 M184 112 L158 132 M70 172 L100 150 M170 172 L140 150 M100 208 L108 188 M140 208 L132 188" stroke="#9fb3d6" stroke-opacity=".22" stroke-width="1.2" fill="none"/>
<path d="M120 26 L172 58 L184 112 L170 172 L140 208 L120 214 L100 208 L70 172 L56 112 L68 58 Z" fill="none" stroke="#a9bde0" stroke-opacity=".45" stroke-width="1.5"/>
<path d="M84 152 L156 152 L148 196 L120 204 L92 196 Z" fill="#0a0e16" stroke="#3d7bff" stroke-opacity=".35"/>`;
    const visor = `
<path d="M66 ${K(110 - visH)} L120 ${K(118 - visH)} L174 ${K(110 - visH)} L174 ${K(110 + visH)} L120 ${K(118 + visH)} L66 ${K(110 + visH)} Z" fill="#3d7bff" opacity="${K(.75 * g)}" filter="url(#uglow)"/>
<path d="M70 ${K(110 - visH * .6)} L120 ${K(118 - visH * .6)} L170 ${K(110 - visH * .6)} L170 ${K(110 + visH * .6)} L120 ${K(118 + visH * .6)} L70 ${K(110 + visH * .6)} Z" fill="#cfe0ff"/>`;
    return wrap('u', { defs, svg: `<rect width="240" height="240" fill="url(#ub)"/>${halo}` }, helm + visor + bars, '#3d7bff');
  }
  function arc(cx, cy, r, a0, a1) {
    const p = (a) => [cx + r * Math.cos(a * Math.PI / 180), cy + r * Math.sin(a * Math.PI / 180)];
    const [x0, y0] = p(a0), [x1, y1] = p(a1);
    return `${K(x0)} ${K(y0)} A ${r} ${r} 0 0 1 ${K(x1)} ${K(y1)}`;
  }

  // ── BUDDY · friendly companion bot with a screen face and a bobbing antenna
  function buddy(st) {
    const b = 1 - st.blink, m = st.mouth, t = st.t, bob = Math.sin(t * 2.2) * 3;
    const eyeH = K(Math.max(3, 30 * b));
    const defs = `<radialGradient id="bb" cx="50%" cy="40%" r="75%"><stop offset="0" stop-color="#0f3a44"/><stop offset="1" stop-color="#03141a"/></radialGradient>
<linearGradient id="bh" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#ffffff"/><stop offset="1" stop-color="#b9dde4"/></linearGradient>
<filter id="bgl"><feGaussianBlur stdDeviation="4"/></filter>`;
    const mouth = m < 0.06
      ? `<path d="M100 150 Q120 166 140 150" stroke="#5ff3ff" stroke-width="5" fill="none" stroke-linecap="round"/>`
      : `<path d="M98 146 Q120 ${K(150 + 26 * m)} 142 146 Z" fill="#5ff3ff"/><path d="M106 ${K(150 + 10 * m)} Q120 ${K(150 + 18 * m)} 134 ${K(150 + 10 * m)}" stroke="#0b2a31" stroke-width="3" fill="none" opacity="${K(m)}"/>`;
    const body = `
<g transform="translate(0 ${K(bob)})">
<line x1="120" y1="50" x2="120" y2="30" stroke="#b9dde4" stroke-width="4"/>
<circle cx="120" cy="26" r="9" fill="#19c3d6" filter="url(#bgl)" opacity="${K(.6 + .4 * st.glow)}"/><circle cx="120" cy="26" r="6" fill="#bff8ff"/>
<rect x="40" y="96" width="20" height="44" rx="10" fill="#19c3d6"/><rect x="180" y="96" width="20" height="44" rx="10" fill="#19c3d6"/>
<rect x="52" y="48" width="136" height="130" rx="46" fill="url(#bh)"/>
<rect x="66" y="66" width="108" height="96" rx="32" fill="#06232a"/>
<rect x="66" y="66" width="108" height="96" rx="32" fill="none" stroke="#19c3d6" stroke-opacity=".5"/>
<rect x="${K(88 - 9)}" y="${K(110 - eyeH / 2)}" width="18" height="${eyeH}" rx="9" fill="#5ff3ff"/>
<rect x="${K(152 - 9)}" y="${K(110 - eyeH / 2)}" width="18" height="${eyeH}" rx="9" fill="#5ff3ff"/>
<ellipse cx="80" cy="140" rx="9" ry="5" fill="#ff8fb1" opacity=".35"/><ellipse cx="160" cy="140" rx="9" ry="5" fill="#ff8fb1" opacity=".35"/>
${mouth}
<path d="M84 192 Q120 214 156 192 L164 240 L76 240 Z" fill="#d6eef2"/><circle cx="120" cy="214" r="7" fill="#19c3d6" opacity="${K(.5 + .5 * st.glow)}"/>
</g>`;
    return wrap('b', { defs, svg: `<rect width="240" height="240" fill="url(#bb)"/>` }, body, '#19c3d6');
  }

  // ── BOB · illustrated portrait of the panel's owner (big curly hair, salt-and-pepper stubble, turtleneck)
  function rnd(i) { const x = Math.sin(i * 127.1 + 311.7) * 43758.5453; return x - Math.floor(x); }
  function bob(st) {
    const b = clamp(st.blink, 0, 1), m = st.mouth, t = st.t, sway = Math.sin(t * 1.3) * 1.2;
    const defs = `<radialGradient id="ob" cx="50%" cy="35%" r="80%"><stop offset="0" stop-color="#2a3442"/><stop offset="1" stop-color="#0b0f16"/></radialGradient>
<radialGradient id="osk" cx="45%" cy="38%" r="70%"><stop offset="0" stop-color="#e6b99c"/><stop offset=".65" stop-color="#d09a7c"/><stop offset="1" stop-color="#a8705a"/></radialGradient>
<linearGradient id="otn" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#d0d2cc"/><stop offset="1" stop-color="#a3a69f"/></linearGradient>
<radialGradient id="ohr" cx="45%" cy="40%" r="65%"><stop offset="0" stop-color="#46301f"/><stop offset="1" stop-color="#1a110a"/></radialGradient>
<pattern id="oscan" width="4" height="4" patternUnits="userSpaceOnUse"><rect width="4" height="1" fill="#cfe0ff" opacity=".05"/></pattern>`;
    // hair: a big, messy cloud of curls (deterministic, so frames match)
    let back = '', front = '', curlsS = '';
    for (let i = 0; i < 64; i++) {
      const a = Math.PI * (1.02 + 0.96 * rnd(i)), rr = 52 + 22 * rnd(i + 50);
      const x = 120 + rr * 1.12 * Math.cos(a), y = 104 + rr * 0.95 * Math.sin(a) + (Math.abs(Math.cos(a)) > .8 ? 26 * rnd(i + 9) : 0);
      const r = 11 + 9 * rnd(i + 100);
      back += `<circle cx="${K(x)}" cy="${K(y)}" r="${K(r)}" fill="url(#ohr)"/>`;
    }
    // side volume down to the jaw
    for (let i = 0; i < 10; i++) {
      const side = i % 2 ? 1 : -1, y = 108 + 7 * i, x = 120 + side * (54 + 8 * rnd(i + 200));
      back += `<circle cx="${K(x)}" cy="${y}" r="${K(12 + 5 * rnd(i + 210))}" fill="url(#ohr)"/>`;
    }
    for (let i = 0; i < 60; i++) {
      const a = Math.PI * (1.0 + rnd(i + 300)), rr = 40 + 40 * rnd(i + 400);
      const x = 120 + rr * 1.15 * Math.cos(a), y = 100 + rr * Math.sin(a), r = 3 + 4 * rnd(i + 500), rot = Math.floor(360 * rnd(i + 600));
      curlsS += `<path d="M${K(x - r)} ${K(y)} a${K(r)} ${K(r)} 0 1 1 ${K(r * 1.1)} ${K(r * .8)}" stroke="${rnd(i + 700) > .5 ? '#6e4c33' : '#2a1b11'}" stroke-width="1.3" fill="none" opacity=".38" transform="rotate(${rot} ${K(x)} ${K(y)})"/>`;
    }
    // fringe curls falling on the forehead
    const fr = [[92,84,12],[107,74,13],[125,72,12],[141,78,13],[154,90,10],[83,96,9],[117,84,7],[133,88,6]];
    for (const [x, y, r] of fr) front += `<circle cx="${x}" cy="${y}" r="${r}" fill="url(#ohr)"/><path d="M${x - r * .6} ${y + r * .3} a${r * .55} ${r * .55} 0 1 0 ${r * .9} ${r * .2}" stroke="#6e4c33" stroke-width="1.4" fill="none" opacity=".5"/>`;
    const lid = (cx) => `<path d="M${cx - 12} 119 Q${cx} 106 ${cx + 12} 119 L${cx + 12} ${K(108 + 12 * b)} Q${cx} ${K(104 + 14 * b)} ${cx - 12} ${K(108 + 12 * b)} Z" fill="#c38c70"/>`;
    const eye = (cx) => `<ellipse cx="${cx}" cy="119" rx="10.5" ry="6" fill="#efe8e0"/><circle cx="${cx + 1}" cy="119" r="4.6" fill="#4a2f1e"/><circle cx="${cx + 1}" cy="119" r="2.1" fill="#120b07"/><circle cx="${cx + 2.4}" cy="117.4" r="1.1" fill="#fff"/>${lid(cx)}<path d="M${cx - 12} 119 Q${cx} ${K(109 + 10 * b)} ${cx + 12} 119" stroke="#4a2e20" stroke-width="1.7" fill="none"/><path d="M${cx - 9} 125 Q${cx} 128 ${cx + 9} 125" stroke="#a8705a" stroke-width="1" fill="none" opacity=".7"/>`;
    const mo = m < .05
      ? `<path d="M106 167 Q120 172 134 166" stroke="#7e4337" stroke-width="3" fill="none" stroke-linecap="round"/>`
      : `<path d="M105 165 Q120 ${K(164 - 2 * m)} 135 165 Q120 ${K(167 + 20 * m)} 105 165 Z" fill="#45201a"/><path d="M109 166 Q120 165.5 131 166 L130 ${K(168 + 2 * m)} Q120 ${K(169 + 2 * m)} 110 ${K(168 + 2 * m)} Z" fill="#efe8de" opacity="${K(clamp(m * 2, 0, 1))}"/><path d="M105 165 Q120 161 135 165" stroke="#7e4337" stroke-width="2.4" fill="none"/>`;
    const body = `
<g transform="translate(${K(sway)} 0)">
${back}
<path d="M28 240 Q34 204 80 192 Q120 206 160 192 Q206 204 212 240 Z" fill="url(#otn)"/>
<path d="M28 240 Q34 204 80 192" stroke="#bfc2bb" stroke-width="2" fill="none" opacity=".6"/>
<path d="M120 72 C150 72 166 98 164 130 C162 166 146 198 120 200 C94 198 78 166 76 130 C74 98 90 72 120 72 Z" fill="url(#osk)"/>
<ellipse cx="76" cy="134" rx="6" ry="11" fill="#bf8669"/><ellipse cx="164" cy="134" rx="6" ry="11" fill="#bf8669"/>
<path d="M82 150 C86 182 104 199 120 200 C136 199 154 182 158 150 C152 170 140 180 120 180 C100 180 88 170 82 150 Z" fill="#6a625c" opacity=".5"/>
<path d="M102 160 Q120 152 138 160 Q130 157 120 157 Q110 157 102 160 Z" fill="#6a625c" opacity=".5"/>
<path d="M90 176 Q120 196 150 176" stroke="#8d8680" stroke-width="10" fill="none" opacity=".18"/>
<path d="M78 196 Q120 218 162 196 L166 216 Q120 238 74 216 Z" fill="#c9ccc5"/><path d="M78 204 Q120 226 162 204" stroke="#9a9d96" stroke-width="1.5" fill="none"/><path d="M76 212 Q120 234 164 212" stroke="#9a9d96" stroke-width="1.2" fill="none" opacity=".7"/>
${eye(101)}${eye(139)}
<path d="M86 106 Q100 97 114 103" stroke="#21150d" stroke-width="5.5" fill="none" stroke-linecap="round"/>
<path d="M126 103 Q140 97 154 106" stroke="#21150d" stroke-width="5.5" fill="none" stroke-linecap="round"/>
<path d="M118 116 Q115 136 109 146 Q117 152 129 147" stroke="#9e6650" stroke-width="2.6" fill="none" stroke-linecap="round"/>
<path d="M122 118 Q127 136 130 145" stroke="#ecc6ad" stroke-width="2.2" fill="none" opacity=".55"/>
${mo}
${front}
${curlsS}
<path d="M126 30 C118 12 136 4 145 13 C153 22 141 33 134 25 C130 20 136 16 139 20" stroke="#2b1d14" stroke-width="5" fill="none" stroke-linecap="round" transform="rotate(${K(Math.sin(t * 2.4) * 7)} 126 34)"/>
</g>
<rect width="240" height="240" fill="url(#oscan)"/>
<path d="M ${arc(120, 120, 110, 200 + t * 15, 250 + t * 15)}" stroke="#b9c2cc" stroke-opacity=".6" stroke-width="2" fill="none"/>
<path d="M ${arc(120, 120, 110, 20 + t * 15, 70 + t * 15)}" stroke="#b9c2cc" stroke-opacity=".6" stroke-width="2" fill="none"/>`;
    return wrap('o', { defs, svg: `<rect width="240" height="240" fill="url(#ob)"/>` }, body, '#b9c2cc');
  }

  // ── FAYE · holographic young woman woven from green light, flowing strands of hair
  function faye(st) {
    const b = 1 - st.blink, m = st.mouth, t = st.t, g = .7 + .3 * st.glow;
    const defs = `<radialGradient id="fb" cx="50%" cy="45%" r="75%"><stop offset="0" stop-color="#0d3320"/><stop offset="1" stop-color="#020b06"/></radialGradient>
<linearGradient id="ff" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#bfffd8" stop-opacity=".95"/><stop offset="1" stop-color="#2fc36b" stop-opacity=".55"/></linearGradient>
<filter id="fgl" x="-30%" y="-30%" width="160%" height="160%"><feGaussianBlur stdDeviation="3"/></filter>`;
    let strands = '';
    for (let i = 0; i < 14; i++) {
      const s = i / 13, x0 = 74 + s * 92, w = Math.sin(t * 1.6 + i * .7) * 5;
      const side = s < .5 ? -1 : 1;
      strands += `<path d="M${K(x0)} 66 C${K(x0 + side * 30)} 90 ${K(x0 + side * (40 + w))} 150 ${K(x0 + side * (30 + w * 1.4))} 204" stroke="#2fc36b" stroke-opacity="${K(.35 + .4 * g)}" stroke-width="2" fill="none"/>`;
    }
    let dots = '';
    for (let i = 0; i < 18; i++) {
      const a = i * 2.39996 + t * .3, r = 96 + 10 * Math.sin(i + t);
      dots += `<circle cx="${K(120 + r * Math.cos(a))}" cy="${K(120 + r * Math.sin(a))}" r="${K(1 + (i % 3) * .6)}" fill="#9dffc4" opacity="${K(.3 + .5 * ((Math.sin(t * 3 + i) + 1) / 2))}"/>`;
    }
    const eye = (cx, d) => `<path d="M${cx - 12} 116 Q${cx} ${K(116 - 9 * b)} ${cx + 12} ${K(116 - 2 * d)} Q${cx} ${K(116 + 6 * b)} ${cx - 12} 116 Z" fill="#eafff2"/>${b > .25 ? `<circle cx="${cx}" cy="115" r="${K(4.6 * b)}" fill="#0d6b3a"/><circle cx="${cx + 1.5}" cy="113.5" r="1.3" fill="#fff"/>` : ''}<path d="M${cx - 13} 116 Q${cx} ${K(116 - 10 * b)} ${cx + 13} ${K(115 - 2 * d)}" stroke="#2fc36b" stroke-width="2" fill="none"/>`;
    const mo = m < .05
      ? `<path d="M107 156 Q120 164 133 156" stroke="#eafff2" stroke-width="2.6" fill="none" stroke-linecap="round"/>`
      : `<path d="M106 155 Q120 ${K(153)} 134 155 Q120 ${K(158 + 16 * m)} 106 155 Z" fill="#0a3a20" stroke="#eafff2" stroke-width="2"/>`;
    const body = `${dots}
<path d="M120 62 C150 62 166 88 164 120 C162 152 144 180 120 182 C96 180 78 152 76 120 C74 88 90 62 120 62 Z" fill="url(#ff)" opacity="${K(.22 * g)}" filter="url(#fgl)"/>
<path d="M120 62 C150 62 166 88 164 120 C162 152 144 180 120 182 C96 180 78 152 76 120 C74 88 90 62 120 62 Z" fill="none" stroke="#9dffc4" stroke-width="1.6" opacity="${K(.8 * g)}"/>
<path d="M120 62 L120 182 M80 104 Q120 96 160 104 M80 140 Q120 150 160 140 M96 70 Q102 120 96 172 M144 70 Q138 120 144 172" stroke="#2fc36b" stroke-opacity=".22" fill="none"/>
${strands}
<path d="M74 92 C82 60 158 52 168 92 C150 74 132 70 120 70 C104 70 88 76 74 92 Z" fill="#2fc36b" opacity="${K(.55 * g)}"/>
${eye(102, 0)}${eye(138, 1)}
<path d="M90 102 Q102 96 112 100" stroke="#9dffc4" stroke-width="2.4" fill="none" stroke-linecap="round"/><path d="M128 100 Q138 96 150 102" stroke="#9dffc4" stroke-width="2.4" fill="none" stroke-linecap="round"/>
<path d="M120 122 Q117 136 121 140" stroke="#9dffc4" stroke-width="1.8" fill="none" opacity=".8"/>
${mo}
<path d="M96 186 Q120 196 144 186 L170 240 L70 240 Z" fill="#2fc36b" opacity=".18"/><path d="M96 186 Q120 196 144 186" stroke="#9dffc4" stroke-width="1.5" fill="none" opacity=".7"/>`;
    return wrap('f', { defs, svg: `<rect width="240" height="240" fill="url(#fb)"/>` }, body, '#2fc36b');
  }

  // ── MAYA · tactical low-poly mask, red targeting optics, HUD arcs
  function maya(st) {
    const b = 1 - st.blink, m = st.mouth, t = st.t;
    const defs = `<radialGradient id="mb" cx="50%" cy="45%" r="75%"><stop offset="0" stop-color="#2a0c0c"/><stop offset="1" stop-color="#080202"/></radialGradient>
<linearGradient id="mf" x1="0" y1="0" x2="1" y2="1"><stop offset="0" stop-color="#3b3f47"/><stop offset=".6" stop-color="#17191e"/><stop offset="1" stop-color="#0b0c0f"/></linearGradient>
<filter id="mgl" x="-50%" y="-100%" width="200%" height="300%"><feGaussianBlur stdDeviation="3"/></filter>`;
    const polys = [
      'M120 52 L150 64 L132 96 L120 92', 'M120 52 L90 64 L108 96 L120 92', 'M150 64 L168 104 L140 108 L132 96', 'M90 64 L72 104 L100 108 L108 96',
      'M168 104 L162 146 L140 140 L140 108', 'M72 104 L78 146 L100 140 L100 108', 'M120 92 L132 96 L140 108 L128 140 L120 142 L112 140 L100 108 L108 96',
      'M162 146 L140 184 L130 160 L140 140', 'M78 146 L100 184 L110 160 L100 140', 'M140 184 L120 194 L100 184 L110 160 L130 160'];
    let mask = `<path d="M120 52 L150 64 L168 104 L162 146 L140 184 L120 194 L100 184 L78 146 L72 104 L90 64 Z" fill="#121418"/>`;
    polys.forEach((d, i) => { mask += `<path d="${d} Z" fill="url(#mf)" opacity="${K(.82 + (i % 3) * .06)}" stroke="#ff3b30" stroke-opacity=".28" stroke-width="1"/>`; });
    const slit = (x0, x1, dir) => `<path d="M${x0} ${K(116 - 5 * b)} L${x1} ${K(112 - 5 * b - dir)} L${x1} ${K(114 + 3 * b)} L${x0} ${K(118 + 4 * b)} Z" fill="#ff3b30" filter="url(#mgl)"/><path d="M${x0} ${K(116 - 2 * b)} L${x1} ${K(112 - 2 * b - dir)} L${x1} ${K(114 + 1)} L${x0} ${K(117 + 1.5 * b)} Z" fill="#ffd0cc"/>`;
    const rot = K(t * 40);
    const ret = `<g transform="rotate(${rot} 146 114)"><circle cx="146" cy="114" r="19" fill="none" stroke="#ff3b30" stroke-opacity=".7" stroke-width="1.4" stroke-dasharray="8 6"/></g>
<path d="M146 90 V97 M146 131 V138 M122 114 H129 M163 114 H170" stroke="#ff3b30" stroke-width="1.4" opacity=".8"/>`;
    let wave = '';
    for (let i = 0; i < 11; i++) {
      const h = K(1.5 + 9 * m * (1 - Math.abs(i - 5) / 6) * (0.6 + 0.4 * Math.sin(t * 22 + i * 1.3)));
      wave += `<rect x="${103 + i * 3.2}" y="${K(170 - h / 2)}" width="2" height="${h}" fill="#ff6a5f"/>`;
    }
    const hud = `<path d="M ${arc(120, 120, 104, 130, 230)}" stroke="#ff3b30" stroke-opacity=".5" stroke-width="2" fill="none"/>
<path d="M ${arc(120, 120, 104, -50, 50)}" stroke="#ff3b30" stroke-opacity=".5" stroke-width="2" fill="none"/>
<path d="M24 114 H34 M24 120 H38 M24 126 H32 M206 114 H216 M202 120 H216 M208 126 H216" stroke="#ff3b30" stroke-opacity=".5" stroke-width="1.5"/>
<path d="M ${arc(120, 120, 112, -90 + (t * 60 % 360), -60 + (t * 60 % 360))}" stroke="#ff6a5f" stroke-width="3" fill="none"/>`;
    return wrap('m', { defs, svg: `<rect width="240" height="240" fill="url(#mb)"/>${hud}` }, mask + slit(84, 108, 2) + slit(132, 158, -2) + ret + wave, '#ff3b30');
  }

  // ── CASSIE · the oracle: a serene face of light inside a nebula sphere, orbiting stars
  function cassie(st) {
    const b = clamp(st.blink * .7 + .3, 0, 1), m = st.mouth, t = st.t, g = .75 + .25 * st.glow;
    const defs = `<radialGradient id="cb" cx="50%" cy="50%" r="70%"><stop offset="0" stop-color="#2b1650"/><stop offset=".6" stop-color="#120826"/><stop offset="1" stop-color="#05020b"/></radialGradient>
<radialGradient id="cs" cx="40%" cy="35%" r="70%"><stop offset="0" stop-color="#c9b2ff" stop-opacity=".55"/><stop offset=".5" stop-color="#6b3fd6" stop-opacity=".35"/><stop offset="1" stop-color="#1a0b3a" stop-opacity=".1"/></radialGradient>
<radialGradient id="cn" cx="65%" cy="70%" r="50%"><stop offset="0" stop-color="#ff7ad9" stop-opacity=".35"/><stop offset="1" stop-color="#ff7ad9" stop-opacity="0"/></radialGradient>
<filter id="cgl" x="-50%" y="-50%" width="200%" height="200%"><feGaussianBlur stdDeviation="4"/></filter>`;
    let stars = '';
    for (let i = 0; i < 26; i++) {
      const a = i * 2.39996, rr = 30 + (i * 37 % 70);
      stars += `<circle cx="${K(120 + rr * Math.cos(a))}" cy="${K(120 + rr * Math.sin(a))}" r="${K(.6 + (i % 4) * .35)}" fill="#fff" opacity="${K(.25 + .6 * ((Math.sin(t * 2 + i * 1.3) + 1) / 2))}"/>`;
    }
    let orbit = '', pts = [];
    for (let i = 0; i < 6; i++) {
      const a = t * .5 + i * Math.PI / 3, x = 120 + 104 * Math.cos(a), y = 120 + 36 * Math.sin(a) + 70 * Math.sin(a) * .0;
      pts.push([x, 120 + 104 * Math.sin(a)]);
    }
    pts.forEach(([x, y], i) => { const [x2, y2] = pts[(i + 2) % 6]; orbit += `<line x1="${K(x)}" y1="${K(y)}" x2="${K(x2)}" y2="${K(y2)}" stroke="#b79bff" stroke-opacity=".18"/><circle cx="${K(x)}" cy="${K(y)}" r="2.6" fill="#e2d6ff"/>`; });
    const eye = (cx) => `<path d="M${cx - 12} 118 Q${cx} ${K(118 - 8 * (1 - b))} ${cx + 12} 118" stroke="#f3edff" stroke-width="2.4" fill="none" stroke-linecap="round"/><path d="M${cx - 12} 118 Q${cx} ${K(121 + 3 * (1 - b))} ${cx + 12} 118" stroke="#cdb8ff" stroke-width="1.4" fill="none" opacity=".7"/>${b < .62 ? `<circle cx="${cx}" cy="${K(117 + 1)}" r="${K(3.5 * (1 - b) + .5)}" fill="#fff" filter="url(#cgl)"/>` : ''}`;
    const mo = m < .05 ? `<path d="M111 158 Q120 162 129 158" stroke="#f3edff" stroke-width="2" fill="none" stroke-linecap="round"/>`
      : `<ellipse cx="120" cy="${K(158 + 2 * m)}" rx="${K(8 + 2 * m)}" ry="${K(1.5 + 6 * m)}" fill="#1a0b3a" stroke="#f3edff" stroke-width="1.8"/>`;
    const face = `<path d="M120 70 C146 70 160 94 158 122 C156 150 140 172 120 174 C100 172 84 150 82 122 C80 94 94 70 120 70 Z" fill="#d9c8ff" opacity="${K(.16 * g)}" filter="url(#cgl)"/>
<path d="M120 70 C146 70 160 94 158 122 C156 150 140 172 120 174 C100 172 84 150 82 122 C80 94 94 70 120 70 Z" fill="none" stroke="#e2d6ff" stroke-opacity="${K(.55 * g)}" stroke-width="1.3"/>
<path d="M120 84 L126 94 L120 104 L114 94 Z" fill="#fff" opacity="${K(.6 + .4 * Math.sin(t * 2) ** 2)}" filter="url(#cgl)"/><path d="M120 87 L124 94 L120 101 L116 94 Z" fill="#fff"/>
${eye(102)}${eye(138)}
<path d="M120 124 Q118 136 121 140" stroke="#e2d6ff" stroke-width="1.5" fill="none" opacity=".6"/>${mo}`;
    return wrap('c', { defs, svg: `<rect width="240" height="240" fill="url(#cb)"/><circle cx="120" cy="120" r="96" fill="url(#cs)"/><circle cx="120" cy="120" r="96" fill="url(#cn)"/>${stars}` },
      `<circle cx="120" cy="120" r="96" fill="none" stroke="#b79bff" stroke-opacity="${K(.4 * g)}" stroke-width="1.5"/>${face}${orbit}`, '#9a6bff');
  }

  // ── Extra skins (any character; drawn in that character's colour)
  function orb(st, c) {
    const g = .7 + .3 * st.glow, m = st.mouth, t = st.t, r = 70 + 8 * m + 2 * Math.sin(t * 2);
    const defs = `<radialGradient id="xo" cx="50%" cy="45%" r="55%"><stop offset="0" stop-color="#fff" stop-opacity=".9"/><stop offset=".35" stop-color="${c}"/><stop offset="1" stop-color="${c}" stop-opacity=".1"/></radialGradient>
<filter id="xog" x="-50%" y="-50%" width="200%" height="200%"><feGaussianBlur stdDeviation="10"/></filter>`;
    return wrap('xo', { defs, svg: `<rect width="240" height="240" fill="#05070c"/>` },
      `<circle cx="120" cy="120" r="${K(r + 14)}" fill="${c}" opacity="${K(.35 * g)}" filter="url(#xog)"/><circle cx="120" cy="120" r="${K(r)}" fill="url(#xo)"/>
<circle cx="120" cy="120" r="${K(r + 24)}" fill="none" stroke="${c}" stroke-opacity=".35" stroke-dasharray="3 7" transform="rotate(${K(t * 20)} 120 120)"/>`, c);
  }
  function wire(st, c) {
    const m = st.mouth, t = st.t, R = 74 + 6 * m;
    let s = '';
    for (let i = 0; i < 9; i++) { const a = t * .6 + i * Math.PI / 9, rx = Math.abs(Math.cos(a)) * R; s += `<ellipse cx="120" cy="120" rx="${K(rx)}" ry="${K(R)}" fill="none" stroke="${c}" stroke-opacity="${K(.25 + .45 * Math.abs(Math.sin(a)))}" stroke-width="1.2"/>`; }
    for (let j = -3; j <= 3; j++) { const y = 120 + j * R / 4, rx = Math.sqrt(R * R - (j * R / 4) ** 2); s += `<ellipse cx="120" cy="${K(y)}" rx="${K(rx)}" ry="${K(rx * .18)}" fill="none" stroke="${c}" stroke-opacity=".35" stroke-width="1"/>`; }
    let eq = '';
    for (let i = 0; i < 9; i++) { const h = K(2 + 30 * m * (1 - Math.abs(i - 4) / 5) * (.6 + .4 * Math.sin(t * 20 + i))); eq += `<rect x="${92 + i * 6.5}" y="${K(120 - h / 2)}" width="3.5" height="${h}" rx="1.7" fill="#fff" opacity=".9"/>`; }
    return wrap('xw', { defs: '', svg: `<rect width="240" height="240" fill="#04060a"/>` }, s + eq, c);
  }
  function grid(st, c) {
    const m = st.mouth, t = st.t, b = 1 - st.blink;
    let rings = '';
    for (let i = 0; i < 5; i++) { const r = 24 + i * 18 + 6 * m * Math.sin(t * 12 - i); rings += `<circle cx="120" cy="120" r="${K(r)}" fill="none" stroke="${c}" stroke-opacity="${K(.75 - i * .12)}" stroke-width="${i === 0 ? 3 : 1.4}" stroke-dasharray="${i % 2 ? '2 6' : '0'}" transform="rotate(${K(t * (i % 2 ? -25 : 18))} 120 120)"/>`; }
    let lines = '';
    for (let x = 0; x <= 240; x += 20) lines += `<path d="M${x} 0 V240 M0 ${x} H240" stroke="${c}" stroke-opacity=".08"/>`;
    const eyes = `<rect x="98" y="${K(112 - 5 * b)}" width="12" height="${K(2 + 10 * b)}" rx="3" fill="#fff"/><rect x="130" y="${K(112 - 5 * b)}" width="12" height="${K(2 + 10 * b)}" rx="3" fill="#fff"/>`;
    return wrap('xg', { defs: '', svg: `<rect width="240" height="240" fill="#05070c"/>${lines}` }, rings + eyes + `<rect x="${K(112 - 8 * m)}" y="${K(132)}" width="${K(16 + 16 * m)}" height="${K(2 + 8 * m)}" rx="3" fill="#fff" opacity=".85"/>`, c);
  }

  const SKINS = {
    sentinel: { name: 'Sentinel', fn: altheon, char: 'altheon' },
    companion: { name: 'Companion', fn: buddy, char: 'buddy' },
    portrait: { name: 'Portrait', fn: bob, char: 'bob' },
    lumen: { name: 'Lumen', fn: faye, char: 'faye' },
    vector: { name: 'Vector', fn: maya, char: 'maya' },
    oracle: { name: 'Oracle', fn: cassie, char: 'cassie' },
    orb: { name: 'Orb', fn: orb, tint: true },
    wireframe: { name: 'Wireframe', fn: wire, tint: true },
    holo: { name: 'Holo grid', fn: grid, tint: true },
  };
  function avatarSVG(skin, st, color) { const s = SKINS[skin] || SKINS.orb; return s.fn(Object.assign({ t: 0, blink: 0, mouth: 0, glow: .5 }, st), color || '#3d7bff'); }
  root.AltheonAvatars = { SKINS, avatarSVG };
})(typeof window !== 'undefined' ? window : globalThis);
