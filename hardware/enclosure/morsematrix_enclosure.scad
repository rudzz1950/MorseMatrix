// SPDX-License-Identifier: MIT
// Copyright (c) 2023 Anirudh Bharadwaj — MorseMatrix
//
// MorseMatrix Handheld E2EE Morse Transceiver — Parametric 3D Enclosure (Rev 1.0)
// Matches MorseMatrix_NODEA / MorseMatrix_NODEB 76.0 x 46.0 x 1.6 mm PCB exactly!
//
// Set NODE_CALLSIGN = "ALPHA" or "BRAVO" and PART = "bottom"|"top"|"keycaps"|"assembly"

$fn = 64;

NODE_CALLSIGN = "ALPHA";    // "ALPHA" (Node A) or "BRAVO" (Node B)
PART          = "assembly"; // "bottom", "top", "keycaps", "assembly"

pcb_w         = 76.0;
pcb_h         = 46.0;
pcb_t         = 1.6;
clearance     = 0.4;
wall          = 2.2;
corner_r      = 5.2;
lip_h         = 1.8;

bottom_depth  = 11.5;
top_depth     = 8.5;
total_w       = pcb_w + 2 * (wall + clearance);
total_h       = pcb_h + 2 * (wall + clearance);

mount_holes   = [[4.5, 4.5], [71.5, 4.5], [4.5, 41.5], [71.5, 41.5]];

oled_cx       = 38.0; oled_cy = pcb_h - 17.5; oled_w = 24.5; oled_h = 13.0;
btn_dot_cx    = 18.0; btn_dot_cy  = pcb_h - 31.0;
btn_dash_cx   = 58.0; btn_dash_cy = pcb_h - 31.0;
led_cx        = 38.0; led_cy      = pcb_h - 31.5;
usbc_cx       = 38.0;
pwr_sw_cy     = pcb_h - 24.5;
buzzer_cx     = 10.5; buzzer_cy   = pcb_h - 22.5;

module rounded_box(w, h, z, r) {
    linear_extrude(height = z)
        offset(r = r) offset(r = -r)
            square([w, h], center = false);
}

module bottom_shell() {
    ox = wall + clearance;
    oy = wall + clearance;
    difference() {
        rounded_box(total_w, total_h, bottom_depth, corner_r);
        translate([wall, wall, 2.0])
            rounded_box(total_w - 2*wall, total_h - 2*wall, bottom_depth, corner_r - wall*0.6);

        // USB-C port cutout
        translate([ox + usbc_cx - 4.9, -0.5, bottom_depth - 4.2])
            cube([9.8, wall + 1.5, 4.4]);

        // Right-edge Power Slide Switch slot (SW5)
        translate([total_w - wall - 0.5, oy + pwr_sw_cy - 4.0, bottom_depth - 4.0])
            cube([wall + 1.5, 8.0, 4.2]);

        // Rear M2.5 counterbored screw entries
        for (p = mount_holes) {
            translate([ox + p[0], oy + p[1], -0.2]) cylinder(h = 2.6, d = 5.2);
            translate([ox + p[0], oy + p[1], -0.2]) cylinder(h = bottom_depth + 1, d = 2.7);
        }
    }

    // 4x PCB support standoffs
    for (p = mount_holes) {
        difference() {
            translate([ox + p[0], oy + p[1], 2.0]) cylinder(h = 5.5, d = 6.2);
            translate([ox + p[0], oy + p[1], 1.8]) cylinder(h = 6.0, d = 2.7);
        }
    }

    // Internal 1000mAh LiPo retention ribs
    translate([ox + 12.0, oy + 6.0, 2.0]) cube([1.4, 34.0, 3.8]);
    translate([ox + 63.0, oy + 6.0, 2.0]) cube([1.4, 34.0, 3.8]);
}

module top_shell() {
    ox = wall + clearance;
    oy = wall + clearance;
    difference() {
        union() {
            rounded_box(total_w, total_h, top_depth, corner_r);
            translate([wall + 0.2, wall + 0.2, -lip_h])
                difference() {
                    rounded_box(total_w - 2*(wall + 0.2), total_h - 2*(wall + 0.2), lip_h, corner_r - wall*0.6);
                    translate([1.2, 1.2, -0.2])
                        rounded_box(total_w - 2*(wall + 1.4), total_h - 2*(wall + 1.4), lip_h + 0.4, corner_r - wall*0.8);
                }
        }
        translate([wall, wall, -0.5])
            rounded_box(total_w - 2*wall, total_h - 2*wall, top_depth - 2.2 + 0.5, corner_r - wall*0.6);

        // 0.96" OLED viewing window
        translate([ox + oled_cx - oled_w/2, oy + oled_cy - oled_h/2, top_depth - 3.0])
            cube([oled_w, oled_h, 4.0]);

        // Front Button 1 — DOT
        translate([ox + btn_dot_cx, oy + btn_dot_cy, top_depth - 3.0])
            cylinder(h = 4.0, d = 13.4);

        // Front Button 2 — DASH
        translate([ox + btn_dash_cx, oy + btn_dash_cy, top_depth - 3.0])
            hull() {
                translate([-3.0, 0, 0]) cylinder(h = 4.0, d = 11.4);
                translate([ 3.0, 0, 0]) cylinder(h = 4.0, d = 11.4);
            }

        // WS2812B E2EE Status LED hole
        translate([ox + led_cx, oy + led_cy, top_depth - 3.0])
            cylinder(h = 4.0, d = 3.2);

        // Piezo buzzer acoustic grille
        for (dy = [-2.5, 0, 2.5]) {
            translate([ox + buzzer_cx - 3.2, oy + buzzer_cy + dy - 0.5, top_depth - 3.0])
                cube([6.4, 1.0, 4.0]);
        }

        // Embossed MorseMatrix callsign
        translate([ox + 38.0, oy + pcb_h - 5.2, top_depth - 0.6])
            linear_extrude(height = 0.8)
                text(str("MORSEMATRIX ", NODE_CALLSIGN), size = 3.1, halign = "center", valign = "center", font = "Liberation Sans:style=Bold");
    }

    // 4x M2.5 Heat-Set Brass Insert Bosses
    for (p = mount_holes) {
        difference() {
            translate([ox + p[0], oy + p[1], 0.0]) cylinder(h = top_depth - 2.2, d = 6.2);
            translate([ox + p[0], oy + p[1], -0.2]) cylinder(h = 5.0, d = 3.6);
        }
    }
}

module keycaps() {
    ox = wall + clearance;
    oy = wall + clearance;

    translate([ox + btn_dot_cx, oy + btn_dot_cy, 0]) {
        cylinder(h = 1.2, d = 15.6);
        cylinder(h = 5.2, d = 12.6);
        translate([0, 0, 5.2]) scale([1, 1, 0.55]) sphere(d = 5.0);
    }

    translate([ox + btn_dash_cx, oy + btn_dash_cy, 0]) {
        hull() {
            translate([-3.0, 0, 0]) cylinder(h = 1.2, d = 13.6);
            translate([ 3.0, 0, 0]) cylinder(h = 1.2, d = 13.6);
        }
        hull() {
            translate([-3.0, 0, 0]) cylinder(h = 5.2, d = 10.6);
            translate([ 3.0, 0, 0]) cylinder(h = 5.2, d = 10.6);
        }
        translate([-4.0, -1.1, 5.2]) cube([8.0, 2.2, 1.4]);
    }
}

if (PART == "bottom") {
    bottom_shell();
} else if (PART == "top") {
    top_shell();
} else if (PART == "keycaps") {
    keycaps();
} else {
    color("#1E293B") bottom_shell();
    translate([0, 0, bottom_depth + 0.1]) color(NODE_CALLSIGN == "ALPHA" ? "#B91C1C" : "#1D4ED8") top_shell();
    translate([0, 0, bottom_depth + top_depth - 3.6]) color("#F8FAFC") keycaps();
}
