// Xiao Audio Sync enclosure: base, front panel and lid for the XIAO ESP32-C5 and the INMP441 breakout.
// Render one part with: openscad -o out.stl -D 'part="base"' xiao_audio_sync_case.scad
// Parts: base, panel, lid, assembly. Checks (must render empty with press=-0.05): check_panel, check_mic,
// check_xiao, check_usb, check_cable, check_lid. The panel is small: reprint it to tune `press`.
part = "assembly";  // [base, panel, lid, assembly]
show_boards = true; // board models in the assembly; turn off before exporting (STL/3MF)

$fn = 64;
eps = 0.01;

// ---- print fit ----
press = 0.15;      // pin oversize for the interference fit in the mic notches; tune by reprinting the panel
clear = 0.3;       // clearance around the XIAO and between the lid lip and the walls

// ---- case ----
wall = 2;
floor_t = 1.6;
lid_t = 1.6;
corner_r = 3;

// ---- INMP441 breakout (Kyrill's measurements; PCB thickness assumed) ----
mic_d = 14;
notch_w = 2.5;       // U-notches at 12 and 6 o'clock, assumed semicircular
mic_pcb_t = 1.6;
mic_parts_h = 1.2;   // mic package and passives on the chip side
pin_spacing = mic_d; // pin centres sit on the board edge, in the notch centres
pin_len = mic_pcb_t + 0.4;
pin_tip = 0.4;       // chamfer at the pin tip
mic_hole_d = 5;
mic_hole_chamfer = 1;  // 45 degrees, on the outside

// ---- XIAO ESP32-C5 (datasheet 21 x 17.8 mm; other values assumed) ----
xiao_l = 21;
xiao_w = 17.8;
xiao_pcb_t = 1.2;
xiao_parts_h = 3;      // tallest component above the PCB (shield, U.FL)
usb_w = 8.94;
usb_h = 3.2;
usb_d = 7.35;
usb_overhang = 1;      // receptacle front beyond the PCB edge
edge_pads = 2.5;       // castellated pads along the long edges: no lid posts here
pad_pitch = 2.54;      // 7 castellated pads per long edge, centred on the board
pads_n = 7;
pad_len = 1.6;         // pad plus solder fillet, along the edge
fillet_out = 0.6;      // solder and wire beyond the board edge
fillet_up = 1.0;       // solder fillet above the PCB top
ufl_h = 2.5;           // U.FL plug top above the PCB (mated)
ufl_xy = [xiao_l / 2 - 2.5, xiao_w / 2 - 4];  // end opposite the USB-C (Kyrill); side not known: sweep y in -4.9..4.9
cable_d = 1.4;         // antenna coax with margin
plug_mould = [10.5, 6];  // USB-C cable plug moulding (w x h)

// ---- inserts (M2 heat-set) ----
insert_d = 3.2;
insert_depth = 5;
boss_d = 6.5;

// ---- board models ----
// Port (plain) side at z = 0, chip side up; notches on the y axis.
module mic_board() {
  difference() {
    cylinder(d = mic_d, h = mic_pcb_t);
    for (s = [-1, 1]) translate([0, s * mic_d / 2, -eps]) cylinder(d = notch_w, h = mic_pcb_t + 2 * eps);
  }
  translate([-2.5, -2, mic_pcb_t]) cube([5, 4, mic_parts_h]);
}

// PCB centred on x/y, bottom at z = 0; USB-C at -x.
module xiao_board() {
  translate([-xiao_l / 2, -xiao_w / 2, 0]) cube([xiao_l, xiao_w, xiao_pcb_t]);
  translate([-xiao_l / 2 - usb_overhang, -usb_w / 2, xiao_pcb_t]) cube([usb_d, usb_w, usb_h]);
  translate([-xiao_l / 2 + usb_d - usb_overhang, -xiao_w / 2 + edge_pads, xiao_pcb_t])
    cube([xiao_l - usb_d + usb_overhang - 1, xiao_w - 2 * edge_pads, xiao_parts_h]);
  // keep-outs: castellated pads with solder fillets and wires
  for (i = [0 : pads_n - 1], s = [-1, 1])
    translate([(i - (pads_n - 1) / 2) * pad_pitch - pad_len / 2, s > 0 ? xiao_w / 2 - 1 : -xiao_w / 2 - fillet_out, -0.5])
      cube([pad_len, 1 + fillet_out, xiao_pcb_t + 0.5 + fillet_up]);
}

// Antenna coax from the U.FL, over the parts, to the slot in the rear wall (in the case frame).
module antenna_cable() {
  pcb_top = floor_t + rib_h + xiao_pcb_t;
  x0 = wall + xiao_x0 + xiao_l / 2;
  y0 = wall + in_w / 2;
  pts = [[x0 + ufl_xy[0], y0 + ufl_xy[1], pcb_top + ufl_h - cable_d / 2],
         [x0 + ufl_xy[0] - 2, y0 + ufl_xy[1], pcb_top + xiao_parts_h + cable_d / 2],
         [x0 - xiao_l / 2 + usb_d, ant_slot_y, pcb_top + xiao_parts_h + cable_d / 2],
         [-1, ant_slot_y, ant_slot_bottom + cable_d / 2]];
  for (k = [0 : len(pts) - 2]) hull() for (q = [pts[k], pts[k + 1]]) translate(q) sphere(d = cable_d, $fn = 16);
}

// USB-C cable plug moulding, from the receptacle face outward (in the case frame).
module usb_plug() {
  translate([wall + usb_gap - 15, usb_cy - plug_mould[0] / 2, usb_cz - plug_mould[1] / 2]) cube([15, plug_mould[0], plug_mould[1]]);
}

// ---- mic features, in the mic frame (wall face at z = 0, wall at z < 0) ----
module mic_pins() {
  for (s = [-1, 1]) translate([0, s * pin_spacing / 2, 0]) {
    cylinder(d = notch_w + press, h = pin_len - pin_tip + eps);
    translate([0, 0, pin_len - pin_tip]) cylinder(d1 = notch_w + press, d2 = notch_w + press - 2 * pin_tip, h = pin_tip);
  }
}

module mic_opening(t = wall) {
  translate([0, 0, -t - eps]) cylinder(d = mic_hole_d, h = t + 2 * eps);
  translate([0, 0, -t - eps]) cylinder(d1 = mic_hole_d + 2 * mic_hole_chamfer, d2 = mic_hole_d, h = mic_hole_chamfer + eps);
}

// ---- layout (x: rear wall with USB-C -> front wall with mic; y: width; z: up) ----
rib_h = 2;                 // XIAO above the floor: room for solder joints underneath
usb_gap = 0.2;             // receptacle face to the inner face of the rear wall
boss_c = 3.25;             // boss centre from the outer faces
boss_reach = boss_c + boss_d / 2 - wall;  // how far a boss reaches into the inside
in_w = xiao_w + 2 * clear + 2 * boss_reach;
xiao_x0 = usb_gap + usb_overhang;          // PCB rear edge, from the inner face of the rear wall
mic_gap = 11.8;                            // PCB front edge to the inner face of the front wall
in_l = xiao_x0 + xiao_l + mic_gap;
lip_h = 1.5;
mic_cz = 9;                                // mic centre above the floor (inside)
in_h = 19.5;
// removable front panel: slides down into grooves behind 1 mm front lips; the lid holds it down
panel_t = 2;
front_lip = 2;         // thick enough after the rounded corners (see the lip assert)
groove = 1;            // into each side wall
floor_groove = 0.8;
panel_clear = 0.2;
panel_x = wall + in_l; // back face of the panel = the inner front face
out = [in_l + wall + panel_t + front_lip, in_w + 2 * wall, floor_t + in_h];

usb_cut = [12, 7];
usb_cy = wall + in_w / 2;
usb_cz = floor_t + rib_h + xiao_pcb_t + usb_h / 2;
ant_slot_w = 2;
ant_slot_y = usb_cy + usb_cut[0] / 2 + 1.6;  // centre, between the USB-C cutout and the corner boss
ant_slot_bottom = floor_t + 4.3;  // lowest point of the slot; checked against the U.FL cable height

// front bosses stand behind the panel groove
boss_xy = [for (x = [boss_c, panel_x - panel_clear - boss_d / 2 - 0.1], y = [boss_c, out[1] - boss_c]) [x, y]];

module mic_place() {
  translate([wall + in_l, wall + in_w / 2, floor_t + mic_cz]) rotate([0, -90, 0]) rotate([0, 0, 90]) children();
}

module xiao_place() {
  translate([wall + xiao_x0 + xiao_l / 2, wall + in_w / 2, floor_t + rib_h]) children();
}

module rounded_box(size, r) {
  hull() for (x = [r, size[0] - r], y = [r, size[1] - r]) translate([x, y, 0]) cylinder(r = r, h = size[2]);
}

// Supports under the PCB corners (free of the edge pads) and L-shaped corner fences that locate it.
module xiao_supports() {
  pad = [1.8, 2.5];   // x stays inside the 2.1 mm between the board end and the first castellated pad
  leg = 1.8;          // fence leg along the long edge, same limit
  xiao_place() for (sx = [-1, 1], sy = [-1, 1]) {
    translate([sx * (xiao_l / 2 - pad[0] / 2) - pad[0] / 2, sy * (xiao_w / 2 - pad[1] / 2) - pad[1] / 2, -rib_h]) cube([pad[0], pad[1], rib_h]);
    fence_h = rib_h + xiao_pcb_t + 1;
    // fence for the (+x, +y) corner, mirrored to the others; it stays outside the PCB by `clear`
    mirror([sx < 0 ? 1 : 0, 0, 0]) mirror([0, sy < 0 ? 1 : 0, 0])
      translate([xiao_l / 2 + clear, xiao_w / 2 + clear, -rib_h]) {
        translate([0, -3, 0]) cube([1.2, 4.2, fence_h]);
        translate([-clear - leg, 0, 0]) cube([clear + leg + 1.2, 1.2, fence_h]);
      }
  }
}

module base() {
  difference() {
    union() {
      difference() {
        rounded_box(out, corner_r);
        translate([wall, wall, floor_t]) cube([in_l, in_w, in_h + eps]);
      }
      intersection() {
        rounded_box(out, corner_r);
        for (b = boss_xy) translate([b[0], b[1], 0]) cylinder(d = boss_d, h = out[2]);
      }
      xiao_supports();
    }
    for (b = boss_xy) translate([b[0], b[1], out[2] - insert_depth]) cylinder(d = insert_d, h = insert_depth + eps);
    // panel groove, and the opening in front of the panel between the lips
    translate([panel_x - panel_clear, wall - groove - panel_clear, floor_t - floor_groove - panel_clear])
      cube([panel_t + 2 * panel_clear, in_w + 2 * (groove + panel_clear), out[2]]);
    translate([panel_x, wall, floor_t]) cube([panel_t + front_lip + eps, in_w, out[2]]);
    // USB-C cutout in the rear wall
    translate([-eps, usb_cy - usb_cut[0] / 2, usb_cz - usb_cut[1] / 2]) cube([wall + 2 * eps, usb_cut[0], usb_cut[1]]);
    // antenna cable slot, open at the top edge
    translate([-eps, ant_slot_y - ant_slot_w / 2, ant_slot_bottom + ant_slot_w / 2])
      cube([wall + 2 * eps, ant_slot_w, out[2]]);
    translate([-eps, ant_slot_y, ant_slot_bottom + ant_slot_w / 2]) rotate([0, 90, 0]) cylinder(d = ant_slot_w, h = wall + 2 * eps);
  }
}

// Front panel in its place in the case, with the mic pins and the opening.
module panel() {
  difference() {
    translate([panel_x, wall - groove, floor_t - floor_groove])
      cube([panel_t, in_w + 2 * groove, out[2] - panel_clear - (floor_t - floor_groove)]);
    mic_place() mic_opening(panel_t);
  }
  mic_place() mic_pins();
}

// Outside face down, pins up.
module panel_print() {
  translate([0, 0, panel_x + panel_t]) rotate([0, 90, 0]) panel();
}

// ---- lid: z = 0 is the top of the base walls; plate above, lip and posts below ----
lip_t = 1.2;
screw_d = 2.4;              // M2 clearance
head_d = 4.4;               // M2 head counterbore
head_depth = 0.8;
lid_hole_xy = boss_xy;
post_d = 3;
post_gap = 0.1;             // posts stop this far above their targets (part heights are estimates)
// post positions in the XIAO frame: on the USB-C shell, and on the component area
// The second post sits mid-board on the side away from the antenna slot, so that the coax from the U.FL
// (front end, any side) can pass it.
post_xy = [[-xiao_l / 2 - usb_overhang + usb_d / 2, 0, usb_h], [0, -3, xiao_parts_h]];

module lid() {
  difference() {
    union() {
      rounded_box([out[0], out[1], lid_t], corner_r);
      // locating lip inside the walls, cut away at the bosses
      difference() {
        translate([wall + clear, wall + clear, -lip_h]) cube([in_l - 2 * clear, in_w - 2 * clear, lip_h]);
        translate([wall + clear + lip_t, wall + clear + lip_t, -lip_h - eps])
          cube([in_l - 2 * clear - 2 * lip_t, in_w - 2 * clear - 2 * lip_t, lip_h + 2 * eps]);
        for (b = boss_xy) translate([b[0], b[1], -lip_h - eps]) cylinder(d = boss_d + 2 * clear, h = lip_h + 2 * eps);
      }
      // pressing posts
      for (q = post_xy) {
        top = floor_t + rib_h + xiao_pcb_t + q[2] + post_gap;  // absolute z of the post end
        translate([wall + xiao_x0 + xiao_l / 2 + q[0], wall + in_w / 2 + q[1], top - out[2]])
          cylinder(d = post_d, h = out[2] - top + eps);
      }
    }
    for (b = lid_hole_xy) {
      translate([b[0], b[1], -eps]) cylinder(d = screw_d, h = lid_t + 2 * eps);
      translate([b[0], b[1], lid_t - head_depth]) cylinder(d = head_d, h = head_depth + eps);
    }
  }
}

module lid_placed() { translate([0, 0, out[2]]) lid(); }

// ---- checks ----
assert(mic_d == 14);
assert(abs(pin_spacing - mic_d) < 0.01);
assert(mic_hole_d == 5);

assert(mic_gap >= 10, "room for the mic wires");
// The front lips hold the panel; the rounded corners thin them where the panel edge sits (y = wall - groove).
lip_at_edge = front_lip - panel_clear - (corner_r - sqrt(corner_r * corner_r - pow(corner_r - (wall - groove), 2)));
assert(lip_at_edge >= 1, str("front lip too thin at the panel edge: ", lip_at_edge));
assert(mic_cz - mic_d / 2 >= 1, "mic board clears the floor");
assert(mic_cz + mic_d / 2 <= in_h - 1, "mic board clears the lid");
assert(ant_slot_y - ant_slot_w / 2 - (usb_cy + usb_cut[0] / 2) >= 0.6, "material between the antenna slot and the USB-C cutout");
assert((out[1] - boss_c - insert_d / 2) - (ant_slot_y + ant_slot_w / 2) >= 2, "material between the antenna slot and the insert");
assert(ant_slot_bottom <= floor_t + rib_h + xiao_pcb_t + ufl_h - cable_d, "antenna slot at or below the cable height at the U.FL");

for (q = post_xy) assert(abs(q[1]) + post_d / 2 <= xiao_w / 2 - edge_pads, "lid posts stay off the edge pads");
assert(lid_hole_xy == boss_xy, "lid holes on the boss centres");

if (part == "panel") panel_print();
if (part == "base") base();
if (part == "lid") translate([0, 0, lid_t]) rotate([180, 0, 0]) lid();  // outside face down for printing
if (part == "assembly") {
  base();
  color("lightgrey") panel();
  %translate([0, 0, 10]) lid_placed();
  if (show_boards) {
    color("darkgreen") xiao_place() xiao_board();
    color("royalblue") mic_place() translate([0, 0, eps]) mic_board();
  }
}
// Boards lie on surfaces; lift them by eps so that touching faces do not count as overlap.
if (part == "check_panel") intersection() { base(); panel(); }
if (part == "check_mic") intersection() { union() { base(); panel(); } mic_place() translate([0, 0, eps]) mic_board(); }
if (part == "check_lid") intersection() {
  translate([0, 0, eps]) lid_placed();
  union() { base(); panel(); xiao_place() xiao_board(); mic_place() translate([0, 0, eps]) mic_board(); antenna_cable(); }
}
if (part == "check_cable") intersection() { base(); antenna_cable(); }
if (part == "check_usb") intersection() { base(); usb_plug(); }
if (part == "check_xiao") intersection() { base(); xiao_place() translate([0, 0, eps]) xiao_board(); }
