import * as THREE from './three.module.min.js';

// Dimensions are in metres. The manual gives the complete cabinet as 1.910 × 2.290 × 0.965.
const materials = {
  steel: 0x9eabb6, shell: 0xe2e5ea, edge: 0x56606b, body: 0x34383f,
  rubber: 0x191b20, pad: 0xf1f0f4, grille: 0x343a46, chrome: 0xb9c6d4,
  ivory: 0xe8ebef, neck: 0x362926,
};
const roles = ['main', 'left', 'right', 'touch'];

function canvasTexture(width, height, paint) {
  const canvas = document.createElement('canvas');
  canvas.width = width;
  canvas.height = height;
  paint(canvas.getContext('2d'), width, height);
  const texture = new THREE.CanvasTexture(canvas);
  texture.colorSpace = THREE.SRGBColorSpace;
  return texture;
}

export function mountCabinet(container, { onSelect, onViewChange }) {
  const scene = new THREE.Scene();
  const root = new THREE.Group();
  scene.add(root);
  const renderer = new THREE.WebGLRenderer({ alpha: true, antialias: true });
  renderer.setClearColor(0, 0);
  renderer.setPixelRatio(Math.min(window.devicePixelRatio || 1, 2));
  const canvas = renderer.domElement;
  canvas.setAttribute('aria-label', 'Rotatable 3D model of the DrumMania Arena cabinet');
  Object.assign(canvas.style, { display: 'block', width: '100%', height: '100%', touchAction: 'none', cursor: 'grab' });
  container.appendChild(canvas);

  const textureLoader = new THREE.TextureLoader();
  const artwork = new Map();
  function photoMaterial(name) {
    if (!artwork.has(name)) {
      const map = textureLoader.load('./textures/' + name + '.webp', () => render());
      map.colorSpace = THREE.SRGBColorSpace;
      artwork.set(name, new THREE.MeshBasicMaterial({map, alphaTest: name === 'marquee' ? 0.5 : 0}));
    }
    return artwork.get(name);
  }

  const palette = Object.fromEntries(Object.entries(materials).map(([key, color]) => [key,
    new THREE.MeshStandardMaterial({ color, roughness: key === 'steel' ? 0.4 : 0.74,
      metalness: key === 'steel' ? 0.4 : 0.08 })
  ]));
  const camera = new THREE.OrthographicCamera(-1, 1, 1, -1, 0.1, 20);
  const light = new THREE.DirectionalLight(0xfff1da, 2.45);
  light.position.set(-3, 5, 4);
  scene.add(light, new THREE.HemisphereLight(0xe1f1ff, 0x6f7576, 1.8));
  const rim = new THREE.DirectionalLight(0xc4f4ed, 1.1);
  rim.position.set(3, 3, -3);
  scene.add(rim);

  let assembly = root;
  function mesh(geometry, material, x, y, z, parent = assembly) {
    const object = new THREE.Mesh(geometry, typeof material === 'string' ? palette[material] : material);
    object.position.set(x, y, z);
    parent.add(object);
    return object;
  }
  function box(x, y, z, w, h, d, material, parent) {
    return mesh(new THREE.BoxGeometry(w, h, d), material, x, y, z, parent);
  }
  function cylinder(x, y, z, top, bottom, height, material, parent) {
    return mesh(new THREE.CylinderGeometry(top, bottom, height, 40), material, x, y, z, parent);
  }
  function beam(a, b, width, material) {
    const start = new THREE.Vector3(...a), end = new THREE.Vector3(...b);
    const midpoint = start.clone().lerp(end, 0.5);
    const direction = end.sub(start);
    const member = box(midpoint.x, midpoint.y, midpoint.z, width, direction.length(), width, material);
    member.quaternion.setFromUnitVectors(new THREE.Vector3(0, 1, 0), direction.normalize());
    return member;
  }
  function profile(points, depth, material, x, y, z) {
    const outline = new THREE.Shape(points.map(([px, py]) => new THREE.Vector2(px, py)));
    return mesh(new THREE.ExtrudeGeometry(outline, { depth, bevelEnabled: true, bevelSize: 0.005,
      bevelThickness: 0.005, bevelSegments: 1 }), material, x, y, z);
  }
  const screenFaces = {};
  const outlines = {};
  const ownerIcons = {};
  const spiceIcon = textureLoader.load('./textures/spice2x.ico', () => render());
  spiceIcon.colorSpace = THREE.SRGBColorSpace;
  const iconMaterial = new THREE.MeshBasicMaterial({map: spiceIcon, transparent: true});
  function display(role, center, size, yaw = 0, pitch = 0) {
    const frame = new THREE.Group();
    frame.position.set(...center);
    frame.rotation.set(pitch, yaw, 0, 'YXZ');
    root.add(frame);
    const [w, h] = size;
    const border = role === 'touch' ? 0.049 : 0.034;
    box(0, 0, -0.036, w + border + 0.012, h + border + 0.012, 0.058, 'steel', frame).userData.role = role;
    box(0, 0, -0.009, w + border, h + border, 0.025, 'ivory', frame).userData.role = role;
    for (const side of [-1, 1]) {
      for (const end of [-1, 1]) {
        const corner = box(side * (w / 2 - 0.029), end * (h / 2 + 0.009),
          0.004, 0.044, 0.003, 0.0015, 'steel', frame);
        corner.userData.role = role;
      }
    }
    outlines[role] = mesh(new THREE.PlaneGeometry(w + 0.01, h + 0.01),
      new THREE.MeshBasicMaterial({ color: 0x799895 }), 0, 0, 0.004, frame);
    outlines[role].userData.role = role;
    screenFaces[role] = mesh(new THREE.PlaneGeometry(w, h), new THREE.MeshBasicMaterial(), 0, 0, 0.005, frame);
    screenFaces[role].userData.role = role;
    const iconSize = Math.min(w, h) * 0.62;
    const icon = mesh(new THREE.PlaneGeometry(iconSize, iconSize), iconMaterial, 0, 0, 0.001, screenFaces[role]);
    icon.userData.role = role;
    icon.visible = false;
    ownerIcons[role] = icon;
  }

  // The motor cabinet wraps forward at both ends. A single extruded footprint
  // keeps the sloped knee recess continuous across the three front panels.
  function deck(footprint, bottom, height, material) {
    const shape = new THREE.Shape(footprint.map(([x, z]) => new THREE.Vector2(x, -z)));
    const solid = mesh(new THREE.ExtrudeGeometry(shape, { depth: height, bevelEnabled: true,
      bevelSegments: 2, bevelSize: 0.006, bevelThickness: 0.006 }), material, 0, bottom, 0);
    solid.rotation.x = -Math.PI / 2;
  }
  const footprint = [[-0.78, -0.36], [0.78, -0.36], [0.80, 0.29], [0.72, 0.32],
    [0.38, -0.035], [-0.38, -0.035], [-0.72, 0.32], [-0.80, 0.29]];
  deck(footprint, 0.058, 0.687, 'shell');
  deck(footprint, 0.745, 0.015, 'chrome');
  for (const side of [-1, 1]) {
    // Dark removable side cladding sits behind the white leading edge.
    const cladding = box(side * 0.796, 0.408, -0.031, 0.011, 0.679, 0.607, 'edge');
    cladding.rotation.y = side * 0.031;
    for (const z of [-0.30, 0.229]) {
      for (const y of [0.086, 0.726]) {
        const rivet = cylinder(side * (0.805 + z * 0.031), y, z, 0.0046, 0.0046, 0.005, 'rubber');
        rivet.rotation.z = Math.PI / 2;
      }
    }
    for (const z of [0.20, -0.27]) {
      cylinder(side * 0.73, 0.045, z, 0.031, 0.035, 0.068, 'rubber');
    }
    box(side * 0.728, 0.415, 0.305, 0.073, 0.68, 0.02, 'shell');
    box(side * 0.74, 1.23, -0.327, 0.043, 0.94, 0.056, 'shell');
    beam([side * 0.205, 1.671, -0.324], [side * 0.446, 2.008, -0.324], 0.054, 'shell');
    box(side * 0.453, 1.816, -0.339, 0.074, 0.364, 0.047, 'rubber');
    beam([side * 0.28, 1.21, -0.324], [side * 0.59, 0.758, -0.324], 0.039, 'shell');
    beam([side * 0.55, 2.02, -0.306], [side * 0.78, 1.985, -0.06], 0.039, 'steel');
  }
  box(0, 2.006, -0.317, 1.49, 0.043, 0.128, 'shell');
  box(0, 1.236, -0.306, 1.49, 0.042, 0.089, 'shell');
  profile([[-0.62, 0], [-0.62, 0.043], [-0.465, 0.267], [0.492, 0.267],
    [0.492, 0.118], [0.679, 0.118], [0.741, 0]], 0.04, 'shell', 0, 2.021, -0.35);
  const marqueeMaterial = photoMaterial('marquee');
  mesh(new THREE.PlaneGeometry(1.12, 0.274), marqueeMaterial, -0.061, 2.152, -0.302);

  // Curved woven grille follows the rounded fronts of the speaker housings.
  const grilleMap = canvasTexture(192, 128, (ctx, w, h) => {
    const sheen = ctx.createRadialGradient(w * 0.48, h * 0.56, 0, w * 0.48, h * 0.56, w * 0.68);
    for (const [stop, shade] of [[0, '#53606c'], [0.30, '#66707a'], [0.36, '#555e69'],
      [0.45, '#78818a'], [0.52, '#59616b'], [0.68, '#68717a'], [1, '#343c46']]) {
      sheen.addColorStop(stop, shade);
    }
    ctx.fillStyle = sheen;
    ctx.fillRect(0, 0, w, h);
    ctx.fillStyle = 'rgba(12,18,26,0.78)';
    for (let y = 1; y < h; y += 4) {
      for (let x = (y % 8 === 1 ? 1 : 3); x < w; x += 4) {
        ctx.beginPath();
        ctx.ellipse(x, y, 1.13, 1.5, -0.38, 0, Math.PI * 2);
        ctx.fill();
      }
    }
    ctx.fillStyle = '#e5e8ec';
    ctx.textAlign = 'center';
    ctx.font = 'italic 9px Arial';
    ctx.fillText('audio-technica', w * 0.5, h * 0.57);
  });
  const grilleMaterial = new THREE.MeshStandardMaterial({map: grilleMap, roughness: 0.79});
  function speaker(x, y, z, w, h, depth, yaw, tilt) {
    const housing = new THREE.Group();
    housing.position.set(x, y, z);
    housing.rotation.set(tilt, yaw, 0, 'YXZ');
    root.add(housing);
    // The moulded enclosure narrows towards the back, with a bowed front.
    const endCap = new THREE.Shape();
    endCap.moveTo(-w * 0.39, depth * 0.65);
    endCap.lineTo(w * 0.39, depth * 0.65);
    endCap.lineTo(w * 0.50, -depth * 0.24);
    endCap.quadraticCurveTo(0, -depth * 0.72, -w * 0.50, -depth * 0.24);
    endCap.closePath();
    const enclosure = mesh(new THREE.ExtrudeGeometry(endCap, {
      depth: h, bevelEnabled: true, bevelSize: 0.003, bevelThickness: 0.003, bevelSegments: 2
    }), 'rubber', 0, -h / 2, 0, housing);
    enclosure.rotation.x = -Math.PI / 2;
    const face = new THREE.PlaneGeometry(w, h * 0.97, 14, 1);
    const vertices = face.attributes.position;
    for (let i = 0; i < vertices.count; i++) {
      const t = 2 * vertices.getX(i) / w;
      vertices.setZ(i, 0.006 + depth * (0.24 + 0.24 * (1 - t * t)));
    }
    face.computeVertexNormals();
    mesh(face, grilleMaterial, 0, 0, 0, housing);
    box(0, h * 0.517, -depth * 0.18, w * 0.43, 0.012, depth * 0.40, 'edge', housing);
    for (const s of [-1, 1]) cylinder(s * w * 0.156, h * 0.555, -depth * 0.18,
      0.0045, 0.0065, 0.006, 'rubber', housing);
  }
  for (const side of [-1, 1]) {
    speaker(side * 0.754, 1.89, -0.087, 0.269, 0.173, 0.212, -side * 0.48, 0.11);
    speaker(side * 0.405, 0.925, -0.118, 0.24, 0.176, 0.153, -side * 0.37, -0.24);
  }
  speaker(-0.685, 0.48, 0.289, 0.116, 0.113, 0.071, 0.67, -0.17);
  speaker(0.815, 0.477, 0.119, 0.129, 0.109, 0.093, 1.20, -0.25);
  const jackPanel = box(-0.658, 0.638, 0.260, 0.071, 0.061, 0.009, 'rubber');
  jackPanel.rotation.y = 0.79;
  const jack = cylinder(-0.652, 0.63, 0.266, 0.01, 0.01, 0.008, 'chrome');
  jack.rotation.set(Math.PI / 2, 0, -0.79);

  const wingWidth = 0.422;
  const angle = 0.65;
  const wingX = 0.586 + Math.cos(angle) * wingWidth / 2;
  const wingZ = -0.19 + Math.sin(angle) * wingWidth / 2;
  const mainHeight = { drum: 1.409, guitar: 1.477 };
  display('main', [0, mainHeight.drum, -0.19], [1.13, 0.636]);
  display('left', [-wingX, 1.444, wingZ], [wingWidth, 0.714], angle);
  display('right', [wingX, 1.444, wingZ], [wingWidth, 0.714], -angle);

  // Slanted touch pedestal and coin door face the player on the right return.
  const consoleYaw = -0.79;
  const door = new THREE.Group();
  door.position.set(0.584, 0.392, 0.189);
  door.rotation.y = consoleYaw;
  root.add(door);
  box(0, 0, 0, 0.20, 0.49, 0.012, 'steel', door);
  box(0, 0, 0.008, 0.19, 0.48, 0.009, 'shell', door);
  box(0.036, 0.028, 0.018, 0.053, 0.139, 0.012, 'chrome', door);
  box(0.036, 0.043, 0.025, 0.016, 0.07, 0.004, 'rubber', door);
  box(0.036, -0.018, 0.025, 0.029, 0.027, 0.004, 'body', door);
  box(0, 0.295, 0, 0.095, 0.05, 0.013, 'steel', door);
  box(0, 0.295, 0.009, 0.067, 0.027, 0.007, 'ivory', door);
  for (const side of [-1, 1]) {
    for (const y of [-0.22, 0.22]) {
      const screw = cylinder(side * 0.084, y, 0.018, 0.004, 0.004, 0.003, 'edge', door);
      screw.rotation.x = Math.PI / 2;
    }
  }
  // The side view of the touch podium is triangular, with a tall rear edge.
  const podium = new THREE.Group();
  podium.position.set(0.672, 0.763, 0.143);
  podium.rotation.y = -0.47;
  root.add(podium);
  const sideProfile = new THREE.Shape([
    new THREE.Vector2(-0.141,0), new THREE.Vector2(0.089,0),
    new THREE.Vector2(0.089,0.248), new THREE.Vector2(-0.141,0.01)
  ]);
  const wedge = mesh(new THREE.ExtrudeGeometry(sideProfile,{depth:0.214, bevelEnabled:false}),
    'body', -0.107, 0, 0, podium);
  wedge.rotation.y = Math.PI / 2;
  display('touch', [0.653, 0.905, 0.203], [0.163, 0.256], -0.47, -0.59);

  const drums = new THREE.Group();
  const guitar = new THREE.Group();
  root.add(drums);
  // Stacked surround, flared cone and fabric dustcap give the woofer depth.
  function faceDisc(x, y, z, radius, depth, material) {
    const disc = cylinder(x, y, z, radius, radius, depth, material);
    disc.rotation.x = Math.PI / 2;
  }
  function ring(x, y, z, radius, thickness, material) {
    mesh(new THREE.TorusGeometry(radius, thickness, 9, 56), material, x, y, z);
  }
  const wooferY = 0.435;
  const flange = [];
  for (let i = 0; i < 8; i++) {
    const theta = (i + 0.5) * Math.PI / 4;
    flange.push([0.245 * Math.sin(theta),0.245 * Math.cos(theta)]);
  }
  profile(flange, 0.013, 'chrome', 0, wooferY, -0.033);
  faceDisc(0, wooferY, -0.017, 0.212, 0.039, 'rubber');
  ring(0, wooferY, 0.007, 0.179, 0.011, 'chrome');
  faceDisc(0, wooferY, 0.005, 0.161, 0.014, 'grille');
  const coneMap = canvasTexture(256, 256, (ctx, width) => {
    const center = width / 2;
    const cone = ctx.createRadialGradient(center - 12, center - 15, 2, center, center, center);
    for (const [offset, color] of [[0, '#90999d'], [0.35, '#707980'], [0.47, '#57616a'],
      [0.5, '#4c555c'], [0.64, '#687078'], [0.89, '#85878a'], [1, '#343940']]) {
      cone.addColorStop(offset, color);
    }
    ctx.fillStyle = cone;
    ctx.fillRect(0, 0, width, width);
    ctx.fillStyle = 'rgba(8,15,18,0.5)';
    for (let y = 2; y < width; y += 4) {
      for (let x = (y % 8 === 2 ? 1 : 3); x < width; x += 4) ctx.fillRect(x, y, 1.8, 1.8);
    }
  });
  mesh(new THREE.CircleGeometry(0.142, 64), new THREE.MeshStandardMaterial({map: coneMap}),
    0, wooferY, 0.015);
  for (let i = 0; i < 8; i++) {
    const theta = (i + 0.5) * Math.PI / 4;
    faceDisc(Math.sin(theta) * 0.198, wooferY + Math.cos(theta) * 0.198, 0.005, 0.006, 0.004, 'chrome');
  }
  for (const [hardware, color, halo] of [[drums, 0x368ad6, 0xb4dbff], [guitar, 0xdb5358, 0xffc0c8]]) {
    assembly = hardware;
    const lightRing = new THREE.MeshStandardMaterial({ color, emissive: color, emissiveIntensity: 0.35 });
    ring(0, wooferY, 0.019, 0.154, 0.0095, lightRing);
    ring(0, wooferY, 0.018, 0.127, 0.004, lightRing);
    ring(0, wooferY, 0.019, 0.174, 0.005,
      new THREE.MeshStandardMaterial({color:halo, emissive:halo, emissiveIntensity:0.2}));
  }
  assembly = drums;
  function pad(x, y, z, radius, pitch, roll, accent) {
    const group = new THREE.Group();
    group.rotation.set(pitch, 0, roll);
    group.position.set(x, y, z);
    drums.add(group);
    cylinder(0, -0.029, 0, radius, radius * 0.85, 0.049, 'rubber', group);
    cylinder(0, -0.030, 0, radius * 0.992, radius * 0.971, 0.010,
      new THREE.MeshStandardMaterial({color: accent, emissive: accent, emissiveIntensity: 0.23}), group);
    cylinder(0, -0.004, 0, radius, radius, 0.021, 'body', group);
    cylinder(0, 0.007, 0, radius * 0.937, radius * 0.956, 0.010, 'chrome', group);
    cylinder(0, 0.014, 0, radius * 0.9, radius * 0.907, 0.011, 'pad', group);
    const upper = y > 0.8;
    const anchorX = upper ? x : x + Math.sign(x) * 0.082;
    const anchorY = upper ? 0.774 : 0.553;
    const anchorZ = upper ? -0.095 : -0.028;
    const plate = box(anchorX, anchorY, anchorZ, 0.112, 0.014, 0.094, 'chrome');
    if (!upper) plate.rotation.x = Math.PI / 2;
    beam([anchorX, anchorY, anchorZ], [x, y - 0.06, z - 0.02], 0.036, 'ivory');
    box(x, y - 0.063, z - 0.022, 0.081, 0.049, 0.056, 'shell');
    for (const side of [-1,1]) {
      const bolt = cylinder(anchorX + side * 0.043, anchorY + (upper ? 0.01 : 0),
        anchorZ + (upper ? 0 : 0.011), 0.005, 0.006, 0.006, 'edge');
      if (!upper) bolt.rotation.x = Math.PI / 2;
    }
  }
  function cymbal(x, y, z, radius, pitch, roll) {
    const group = new THREE.Group();
    group.position.set(x, y, z);
    group.rotation.set(pitch, 0, roll);
    drums.add(group);
    const section = [[0,0.035], [0.032,0.029],[radius * 0.56,0.012],[radius,-0.016],
      [radius * 0.99,-0.023],[radius * 0.56,0.005],[0,-0.003]];
    // On the two crash cymbals only the front sector is the dark rubber strike zone.
    const profile = section.map(([r,h]) => new THREE.Vector2(r,h)).reverse();
    mesh(new THREE.LatheGeometry(profile, 48), 'steel', 0, 0, 0, group);
    const strikeZone = new THREE.LatheGeometry(profile, 36, -1.58, 3.16);
    mesh(strikeZone, 'body', 0, 0.0015, 0, group);
    cylinder(0, 0.034, 0, 0.020, 0.032, 0.012, 'rubber', group);
    cylinder(0, 0.043, 0, 0.010, 0.014, 0.008, 'chrome', group);
    beam([x, 0.71, z - 0.035], [x, y - 0.012, z], 0.017, 'chrome');
  }
  box(0, 0.781, -0.029, 0.359, 0.017, 0.074, 'rubber');
  cymbal(-0.536, 1.133, 0.13, 0.164, 0.46, -0.34);
  cymbal(0.445, 1.143, 0.104, 0.171, 0.45, 0.35);
  cymbal(-0.49, 0.905, 0.352, 0.149, 0.23, -0.19);
  pad(-0.19, 0.921, 0.139, 0.134, 0.59, 0.09, 0x29c855);
  pad(0.107, 0.923, 0.137, 0.135, 0.56, -0.08, 0xcf3529);
  pad(-0.175, 0.688, 0.421, 0.16, 0.20, 0.035, 0xf3c73b);
  pad(0.261, 0.693, 0.348, 0.148, 0.31, -0.1, 0xf56d24);

  for (const [x, yaw] of [[-0.39, 0.22], [0.15, -0.12]]) {
    const pedal = new THREE.Group();
    pedal.position.set(x, 0.05, 0.365);
    pedal.rotation.y = yaw;
    drums.add(pedal);
    box(0, 0.09, -0.093, 0.147, 0.192, 0.052, 'rubber', pedal);
    box(0, -0.016, 0.05, 0.127, 0.031, 0.318, 'rubber', pedal);
    const footboard = new THREE.Group();
    footboard.rotation.x = 0.44;
    pedal.add(footboard);
    box(0, 0.079, 0.039, 0.107, 0.024, 0.266, 'chrome', footboard);
    for (let i = -2; i < 4; i++) box(0, 0.093, i * 0.037, 0.084, 0.004, 0.009, 'body', footboard);
  }

  // Five-button controller hangs from the left bracket on GuitarFreaks.
  assembly = guitar;
  const instrument = new THREE.Group();
  guitar.add(instrument);
  instrument.position.set(-0.404, 0.292, 0.148);
  instrument.rotation.z = 0.075;
  // Local coordinates follow the front diagram, with the origin at the tail.
  instrument.scale.setScalar(0.0011);
  const lacquer = new THREE.MeshPhysicalMaterial({
    color: 0x111218, roughness: 0.22, clearcoat: 1, clearcoatRoughness: 0.15
  });
  // The front face uses the outline's XY coordinates as its texture coordinates.
  const guardFinish = canvasTexture(384, 512, (ctx, w, h) => {
    const sheen = ctx.createLinearGradient(0, h, w, 0);
    for (const [stop, tint] of [[0, '#c4d0cf'], [0.32, '#ecf2ea'], [0.48, '#e2e4ee'],
      [0.63, '#f8f8f5'], [0.84, '#d9ebe8'], [1, '#cbd8db']]) sheen.addColorStop(stop, tint);
    ctx.fillStyle = sheen;
    ctx.fillRect(0, 0, w, h);
    ctx.translate(263, 414);
    ctx.rotate(0.65);
    ctx.font = 'italic bold 15px sans-serif';
    ctx.fillStyle = '#495356';
    ctx.fillText('GITADORA', 0, 0);
  });
  guardFinish.repeat.set(1 / 192, 1 / 256);
  guardFinish.offset.set(64 / 192, -58 / 256);
  const pearl = new THREE.MeshPhysicalMaterial({
    map: guardFinish, roughness: 0.3, metalness: 0.05, clearcoat: 0.5, iridescence: 0.2
  });
  function controllerPlate(outline, depth, bevel, material, z) {
    return mesh(new THREE.ExtrudeGeometry(outline, {
      depth, bevelSize: bevel, bevelThickness: bevel, bevelSegments: 3, curveSegments: 16
    }), material, 0, 0, z, instrument);
  }
  // The long upper horn, tucked waist and broad, round tail are asymmetric.
  const body = new THREE.Shape();
  body.moveTo(-19, 301);
  body.bezierCurveTo(-61, 292, -71, 317, -77, 355);
  body.bezierCurveTo(-80, 378, -92, 383, -98, 355);
  body.bezierCurveTo(-112, 305, -83, 263, -82, 216);
  body.bezierCurveTo(-78, 164, -119, 120, -117, 76);
  body.bezierCurveTo(-118, 27, -69, 8, -10, 6);
  body.bezierCurveTo(48, 2, 112, 10, 125, 53);
  body.bezierCurveTo(145, 111, 96, 150, 88, 194);
  body.bezierCurveTo(78, 240, 117, 263, 111, 298);
  body.bezierCurveTo(108, 321, 96, 321, 91, 302);
  body.bezierCurveTo(79, 264, 45, 260, 18, 281);
  body.closePath();
  controllerPlate(body, 28, 4, lacquer, 0);
  controllerPlate(body, 1.6, 1.6, 'chrome', 31);
  const frontShell = controllerPlate(body, 2, 3, lacquer, 32);
  frontShell.scale.set(0.965, 0.985, 1);
  frontShell.position.y = 2.5;

  const guard = new THREE.Shape();
  guard.moveTo(-44, 277);
  guard.bezierCurveTo(-27, 266, -12, 266, 1, 267);
  guard.bezierCurveTo(42, 258, 77, 248, 94, 292);
  guard.bezierCurveTo(101, 312, 107, 303, 104, 286);
  guard.bezierCurveTo(102, 260, 73, 227, 78, 198);
  guard.bezierCurveTo(79, 156, 113, 123, 115, 90);
  guard.bezierCurveTo(118, 67, 104, 60, 87, 68);
  guard.bezierCurveTo(64, 77, 34, 109, 8, 119);
  guard.bezierCurveTo(-23, 132, -48, 129, -46, 157);
  guard.bezierCurveTo(-45, 198, -38, 231, -47, 257);
  guard.bezierCurveTo(-50, 267, -51, 278, -44, 277);
  controllerPlate(guard, 2, 0.8, pearl, 37);
  function frontDisc(x, y, z, radius, thickness, material) {
    const disc = cylinder(x, y, z, radius, radius, thickness, material, instrument);
    disc.rotation.x = Math.PI / 2;
  }
  for (const [x,y] of [[-87,355],[101,296],[-31,267],[20,260],[-38,152],[78,196],[107,83],
    [-102,74],[4,15],[113,54]]) frontDisc(x, y, 40, 2.8, 2, 'steel');

  const neck = new THREE.Shape();
  neck.moveTo(-22, 255);
  neck.quadraticCurveTo(0, 249, 24, 255);
  neck.lineTo(19, 672);
  neck.lineTo(-18, 672);
  neck.closePath();
  controllerPlate(neck, 16, 2.2, 'neck', 29);
  const head = new THREE.Shape();
  head.moveTo(-18, 660);
  head.bezierCurveTo(-18, 691, -39, 690, -31, 712);
  head.lineTo(4, 806);
  head.quadraticCurveTo(8, 819, 29, 819);
  head.quadraticCurveTo(54, 823, 44, 800);
  head.bezierCurveTo(25, 761, 48, 727, 45, 700);
  head.bezierCurveTo(43, 684, 21, 684, 19, 660);
  head.closePath();
  controllerPlate(head, 20, 2, 'neck', 26);
  for (let i = 0; i < 6; i++) {
    const x = -22 + i * 6.3, y = 700 + i * 19;
    frontDisc(x, y, 48, 6.5, 3, 'chrome');
    frontDisc(x, y, 50, 3, 2, 'steel');
  }
  // The diagram's RGBYP legend identifies five ivory keys on the real controller.
  for (let i = 0; i < 5; i++) {
    const y = 616 - i * 26;
    box(0, y, 47.3, 32, 21, 2.5, 'rubber', instrument);
    box(0, y, 49.5, 27.5, 16.5, 4, 'ivory', instrument);
    if (i % 2 === 0) {
      for (const x of [-7,7]) box(x, y, 51.9, 1, 11, 1, 'pad', instrument);
    }
  }
  for (let i = 0; i < 14; i++) {
    const y = 633 - i * 26;
    box(0, y, 47.3, 36 + i * 0.4, 1.3, 1, 'edge', instrument);
  }
  for (const y of [345,397,449,475]) frontDisc(0, y, 47.7, 2, 1, 'body');
  box(0, 166, 40, 30, 82, 3, 'chrome', instrument);
  box(0, 166, 43, 26, 77, 4, 'rubber', instrument);
  const strum = box(0, 166, 48, 13, 70, 9, lacquer, instrument);
  strum.rotation.y = -0.24;
  const cable = new THREE.CatmullRomCurve3([
    [-0.32, 0.381, 0.171], [-0.22, 0.237, 0.171], [-0.035, 0.139, 0.157],
    [0.152, 0.146, 0.138], [0.27, 0.306, 0.065], [0.286, 0.48, -0.009]
  ].map(p => new THREE.Vector3(...p)));
  mesh(new THREE.TubeGeometry(cable, 40, 0.007, 8, false), 'rubber', 0, 0, 0);
  box(0.286, 0.457, -0.011, 0.087, 0.157, 0.017, 'steel');
  for (const s of [-1, 1]) {
    for (const h of [-1, 1]) faceDisc(0.286 + s * 0.031, 0.457 + h * 0.064, 0.001, 0.005, 0.003, 'rubber');
  }
  box(-0.414, 0.602, 0.079, 0.122, 0.031, 0.161, 'rubber');
  box(-0.41, 0.346, 0.062, 0.227, 0.229, 0.117, 'rubber');
  assembly = root;

  const shadowMap = canvasTexture(128, 128, ctx => {
    const gradient = ctx.createRadialGradient(64, 64, 8, 64, 64, 60);
    gradient.addColorStop(0, 'rgba(11,23,27,0.45)');
    gradient.addColorStop(1, 'rgba(11,23,27,0)');
    ctx.fillStyle = gradient;
    ctx.fillRect(0, 0, 128, 128);
  });
  const shadow = mesh(new THREE.PlaneGeometry(2.62, 1.65),
    new THREE.MeshBasicMaterial({ map: shadowMap, transparent: true, depthWrite: false }), 0, 0.003, 0.05);
  shadow.rotation.x = -Math.PI / 2;

  const overviewTarget = new THREE.Vector3(0, 1.14, 0.03);
  const target = overviewTarget.clone();
  const maxYaw = THREE.MathUtils.degToRad(35);
  const defaultView = {yaw: 0.12, elevation: 0.13};
  let {yaw, elevation} = defaultView;
  let overview = {...defaultView};
  let selectedRole = null, screenArtwork = {main:'drum'}, hovered = null;
  let animationFrame = 0;
  let framing = 0;
  let focusWidth = 1, focusHeight = 1;
  function render() {
    renderer.render(scene, camera);
    if (!selectedRole) onViewChange();
  }
  function updateCamera() {
    camera.position.set(Math.sin(yaw) * Math.cos(elevation), Math.sin(elevation),
      Math.cos(yaw) * Math.cos(elevation)).multiplyScalar(5).add(target);
    camera.lookAt(target);
    const aspect = Math.max(container.clientWidth, 1) / Math.max(container.clientHeight, 1);
    const wide = Math.max(2.52, 2.23 / aspect);
    const close = Math.max(focusHeight * 1.26, focusWidth * 1.18 / aspect);
    const extent = THREE.MathUtils.lerp(wide, close, framing) / 2;
    camera.left = -extent * aspect;
    camera.right = extent * aspect;
    camera.top = extent;
    camera.bottom = -extent;
    camera.updateProjectionMatrix();
    render();
  }
  function resize() {
    renderer.setSize(Math.max(container.clientWidth,1), Math.max(container.clientHeight,1), false);
    updateCamera();
  }
  function moveTo(role) {
    cancelAnimationFrame(animationFrame);
    const start = {target:target.clone(),yaw,elevation,framing};
    const endTarget = overviewTarget.clone();
    let endYaw = overview.yaw, endElevation = overview.elevation;
    if (role) {
      const face = screenFaces[role];
      face.getWorldPosition(endTarget);
      const normal = face.getWorldDirection(new THREE.Vector3());
      endYaw = THREE.MathUtils.clamp(Math.atan2(normal.x, normal.z), -maxYaw, maxYaw);
      endElevation = Math.asin(normal.y);
      focusWidth = face.geometry.parameters.width;
      focusHeight = face.geometry.parameters.height;
    }
    const began = performance.now();
    const reduced = window.matchMedia?.('(prefers-reduced-motion: reduce)').matches;
    function step(time) {
      const t = reduced ? 1 : THREE.MathUtils.clamp((time - began) / 240, 0, 1);
      const ease = t * t * (3 - 2 * t);
      target.lerpVectors(start.target, endTarget, ease);
      yaw = THREE.MathUtils.lerp(start.yaw, endYaw, ease);
      elevation = THREE.MathUtils.lerp(start.elevation, endElevation, ease);
      framing = THREE.MathUtils.lerp(start.framing, role ? 1 : 0, ease);
      updateCamera();
      animationFrame = t < 1 ? requestAnimationFrame(step) : 0;
    }
    step(began);
  }
  function reset() {
    overview = {...defaultView};
    moveTo(null);
  }
  function paint() {
    for (const role of roles) {
      const focus = role === selectedRole || role === hovered;
      const material = screenFaces[role].material;
      const name = screenArtwork[role];
      const spiceManaged = name === 'spice2x';
      ownerIcons[role].visible = spiceManaged;
      const map = name && !spiceManaged ? photoMaterial(name).map : null;
      if (map !== material.map) {
        material.map = map;
        material.needsUpdate = true;
      }
      material.color.setHex(spiceManaged ? 0xe1e7e6 : name ? 0xffffff : 0x888888);
      outlines[role].material.color.setHex(focus ? 0x0a64ff : 0x75818c);
    }
    render();
  }
  const ray = new THREE.Raycaster();
  const pointer = new THREE.Vector2();
  function roleAt(event) {
    const rect = canvas.getBoundingClientRect();
    pointer.set((event.clientX - rect.left) / rect.width * 2 - 1,
      1 - (event.clientY - rect.top) / rect.height * 2);
    ray.setFromCamera(pointer, camera);
    return ray.intersectObject(root, true)[0]?.object.userData.role || null;
  }
  let drag = null;
  canvas.addEventListener('keydown', event => {
    if (selectedRole || event.altKey || event.ctrlKey || event.metaKey) return;
    const step = {ArrowLeft:[-0.08,0], ArrowRight:[0.08,0], ArrowUp:[0,0.04], ArrowDown:[0,-0.04]}[event.key];
    if (!step) return;
    event.preventDefault();
    cancelAnimationFrame(animationFrame);
    animationFrame = 0;
    target.copy(overviewTarget);
    framing = 0;
    yaw = THREE.MathUtils.clamp(yaw + step[0], -maxYaw, maxYaw);
    elevation = THREE.MathUtils.clamp(elevation + step[1], 0.02, 0.38);
    updateCamera();
  });
  canvas.addEventListener('pointerdown', event => {
    if (!event.isPrimary || event.button !== 0) return;
    drag = { id: event.pointerId, x: event.clientX, y: event.clientY, yaw, elevation, moved: false };
    canvas.setPointerCapture(event.pointerId);
  });
  canvas.addEventListener('pointermove', event => {
    if (drag && event.pointerId === drag.id) {
      const dx = event.clientX - drag.x, dy = event.clientY - drag.y;
      drag.moved ||= Math.hypot(dx, dy) > 4;
      if (drag.moved && !selectedRole) {
        cancelAnimationFrame(animationFrame);
        animationFrame = 0;
        target.copy(overviewTarget);
        framing = 0;
        yaw = THREE.MathUtils.clamp(drag.yaw - dx * 0.007, -maxYaw, maxYaw);
        elevation = THREE.MathUtils.clamp(drag.elevation + dy * 0.006, 0.02, 0.38);
        canvas.style.cursor = 'grabbing';
        updateCamera();
      }
    } else {
      const role = roleAt(event);
      if (role !== hovered) { hovered = role; paint(); }
      canvas.style.cursor = role || selectedRole ? 'default' : 'grab';
    }
  });
  canvas.addEventListener('pointerup', event => {
    if (!drag || event.pointerId !== drag.id) return;
    const role = !drag.moved && roleAt(event);
    drag = null;
    canvas.style.cursor = role || selectedRole ? 'default' : 'grab';
    if (role) onSelect(role);
  });
  canvas.addEventListener('lostpointercapture', () => { drag = null; });
  canvas.addEventListener('pointerleave', () => { hovered = null; paint(); });
  const observer = new ResizeObserver(resize);
  observer.observe(container);
  resize();
  paint();
  return {
    reset,
    setInstrument(instrument) {
      const active = instrument === 'guitar' ? guitar : drums;
      const inactive = active === drums ? guitar : drums;
      root.remove(inactive);
      root.add(active);
      const frame = screenFaces.main.parent;
      const newHeight = active === drums ? mainHeight.drum : mainHeight.guitar;
      if (frame.position.y !== newHeight) {
        frame.position.y = newHeight;
        if (selectedRole === 'main') moveTo('main');
      }
      canvas.setAttribute('aria-label', 'Rotatable 3D model of the ' +
        (active === drums ? 'DrumMania' : 'GuitarFreaks') + ' Arena cabinet');
      paint();
    },
    setState(selected, artworkByRole) {
      if ((selected || null) !== selectedRole) {
        if (!selectedRole && !animationFrame) overview = {yaw,elevation};
        selectedRole = selected || null;
        hovered = null;
        moveTo(selectedRole);
      }
      screenArtwork = artworkByRole;
      paint();
    },
    getScreenPositions() {
      const positions = {};
      for (const role of roles) {
        const point = screenFaces[role].getWorldPosition(new THREE.Vector3()).project(camera);
        positions[role] = { x: (point.x + 1) * container.clientWidth / 2, y: (1 - point.y) * container.clientHeight / 2 };
      }
      return positions;
    }
  };
}
