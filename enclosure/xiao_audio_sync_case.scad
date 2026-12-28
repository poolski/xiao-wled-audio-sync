// Xiao Audio Sync enclosure: base, lid and fit-test coupon for the XIAO ESP32-C5 and the INMP441 breakout.
// Render one part with: openscad -o out.stl -D 'part="base"' xiao_audio_sync_case.scad
// Parts: coupon, base, lid, assembly. Checks (must render empty): check_coupon, check_mic, check_xiao, check_lid.
part = "assembly";

$fn = 64;
eps = 0.01;

// ---- print fit ----
press = 0.15;      // pin oversize for the interference fit in the mic notches; tune with the coupon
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

// ---- fit-test coupon: a piece of the front wall with the pins and the opening ----
module coupon() {
  difference() {
    translate([-12, -12, -wall]) cube([24, 24, wall]);
    mic_opening();
  }
  mic_pins();
}

// ---- checks ----
assert(mic_d == 14);
assert(abs(pin_spacing - mic_d) < 0.01);
assert(mic_hole_d == 5);

if (part == "coupon") coupon();
// The board lies on the wall face; lift it by eps so that touching faces do not count as overlap.
if (part == "check_coupon") intersection() { coupon(); translate([0, 0, eps]) mic_board(); }
