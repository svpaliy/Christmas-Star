// =====================================================================
//  8-кутна різдвяна зірка з підсвічуванням (8 × WS2812 смужка + ESP32-S3)
//  Bambu Lab P2S (256×256×256 мм) · прозорий PETG
//
//  Частини (змінюйте `part`, або запускайте з -D 'part="shell"'):
//    "shell" – лицьова частина (друкувати ЛИЦЕМ ВНИЗ, як змодельовано)
//    "cover" – задня кришка із кишенями під смужки
//              (друкувати ВНУТРІШНЬОЮ стороною вниз, як змодельовано)
//    "box"   – коробка під ESP32-S3 + настінне кріплення
//              (друкувати дном вниз, як змодельовано)
//    "assembly" – всі частини зібрані (тільки для перегляду)
// =====================================================================
part = "assembly";
$fn = 48;

// ---------- Форма зірки ----------
N        = 8;
R_out    = 118;    // радіус до вістря  → діаметр 236 мм (< 256 мм стіл)
R_in     = 60;     // радіус до внутрішніх вершин

// ---------- Корпус ----------
wall     = 2.4;    // стінка
front_t  = 2.0;    // лицьова пластина (дифузор)
depth    = 24;     // повна висота корпусу (разом з кришкою)
cover_t  = 3.0;    // товщина кришки
rim      = 1.2;    // зовнішній бортик, що закриває кришку ззаду
fit      = 0.2;    // зазор кришки

// ---------- Гвинти M3 ----------
pilot    = 2.7;    // отвір під саморіз M3 у PETG
clr      = 3.4;    // наскрізний отвір під M3
csk_d    = 6.6;    // діаметр потайної головки
csk_h    = 1.6;
post_r   = 51.5;   // радіус розташування стійок кришки
post_d   = 8;
post_hole_depth = 14;

// ---------- Світлодіодна смужка 8×WS2812 (arduino.ua SKV221: 53×9 мм) ----------
led_L    = 53;
led_W    = 9;
led_tol  = 0.6;
led_x0   = 24;     // відстань від центру до початку смужки
pocket_d = 1.0;    // глибина кишені під плату смужки
hub_d    = 24;     // центральний отвір для проводів

// ---------- Плата ESP32-S3-Zero (Waveshare, ~23.5×18 мм) і перетворювач рівнів ----------
esp_L    = 23.5;   // УВАГА: розміри на сторінці магазину не вказані – виміряйте штангенциркулем
esp_W    = 18.0;
esp_pcb  = 1.2;    // товщина плати
esp_conn = 3.2;    // висота роз'єму USB-C над платою
shf_L    = 15.0;   // 4-канальний перетворювач рівнів (сторінка магазину: 15×12 мм)
shf_W    = 12.0;
pocket_c = 0.4;    // зазор у кишенях
ledge    = 3.5;    // висота п'єдесталів під платами
gap_top  = 6;      // повітря над платами до кришки (для пайки проводів)
part_t   = 2.0;    // перегородка між платами
box_wall = 2.4;
box_floor= 3.0;
pil_x    = 26;     // стовпчики кріплення коробки до кришки (як у кришці v1)
pil_y    = 11;
pil_d    = 8;

// ---------- Настінне кріплення (кейхоли у «крилах» коробки) ----------
key_head = 8.6;    // діаметр отвору для голівки шурупа
key_slot = 3.8;    // ширина прорізі під ніжку
key_len  = 8;      // довжина прорізі
key_y0   = -6;     // нижня точка (отвір), проріз йде вгору
key_x    = 37;     // кейхоли на «вушках» зовні від стовпчиків
usb_w    = 13;     // проріз під USB-C штекер (корпус штекера)
usb_h    = 7.5;
pwr_w    = 6;      // отвір для проводів живлення
pwr_h    = 4;

// ---------- похідні ----------
function star_pts(ro, ri) =
    [for (i = [0 : 2*N-1])
        let (a = 90 + i*180/N, r = (i % 2 == 0) ? ro : ri)
        [r*cos(a), r*sin(a)]];

module star2d(d = 0) offset(delta = d) polygon(star_pts(R_out, R_in));

post_angles = [for (k = [0:N-1]) 90 + 22.5 + 45*k];
shell_h_posts = depth - cover_t;      // стійки закінчуються під кришкою

// =============== ЛИЦЬОВА ЧАСТИНА ===============
module shell() {
    difference() {
        union() {
            difference() {
                linear_extrude(depth) star2d(0);
                translate([0, 0, front_t]) linear_extrude(depth) star2d(-wall);
            }
            for (a = post_angles)
                rotate(a) translate([post_r, 0, front_t - 0.5])
                    cylinder(d = post_d, h = shell_h_posts - front_t + 0.5);
        }
        // уступ під кришку
        translate([0, 0, depth - cover_t])
            linear_extrude(cover_t + 1) star2d(-rim);
        // отвори під саморізи
        for (a = post_angles)
            rotate(a) translate([post_r, 0, shell_h_posts - post_hole_depth])
                cylinder(d = pilot, h = post_hole_depth + 0.1);
    }
}

// =============== ЗАДНЯ КРИШКА (z=0 – внутрішня сторона) ===============
module cover() {
    difference() {
        linear_extrude(cover_t) star2d(-(rim + fit));
        // кишені під 8 смужок (на боці, що дивиться на лицьову пластину)
        for (k = [0:N-1])
            rotate(90 + 45*k)
                translate([led_x0, -(led_W + led_tol)/2, -0.01])
                    cube([led_L + led_tol, led_W + led_tol, pocket_d + 0.01]);
        // центральний отвір для проводів
        translate([0, 0, -1]) cylinder(d = hub_d, h = cover_t + 2);
        // гвинти кришки → стійки корпусу (потай із зовнішнього боку)
        for (a = post_angles)
            rotate(a) translate([post_r, 0, 0]) {
                translate([0, 0, -1]) cylinder(d = clr, h = cover_t + 2);
                translate([0, 0, cover_t - csk_h])
                    cylinder(d1 = clr, d2 = csk_d, h = csk_h + 0.01);
            }
        // гвинти коробки → кришка (потай із внутрішнього боку)
        for (sx = [-1, 1], sy = [-1, 1])
            translate([sx*pil_x, sy*pil_y, 0]) {
                translate([0, 0, -1]) cylinder(d = clr, h = cover_t + 2);
                translate([0, 0, -0.01])
                    cylinder(d1 = csk_d, d2 = clr, h = csk_h + 0.01);
            }
    }
}

// =============== КОРОБКА (ESP32-S3-Zero + перетворювач рівнів) + КЕЙХОЛИ ===============
pw_e    = esp_W + pocket_c;                 // кишеня ESP
pw_s    = shf_W + pocket_c;                 // кишеня перетворювача
iw      = pw_e + part_t + pw_s;             // внутрішня ширина
il      = esp_L + 2*pocket_c;               // внутрішня довжина
ow      = iw + 2*box_wall;
ol      = il + 2*box_wall;
box_h   = box_floor + ledge + esp_pcb + esp_conn + gap_top;   // ≈ 17 мм
x_e0    = -iw/2;                            // ліва межа кишені ESP
x_s0    = -iw/2 + pw_e + part_t;            // ліва межа кишені перетворювача
lip_z   = box_floor + ledge + esp_pcb + 0.3;

module lip(x, dir, y) {
    // клиноподібний язичок, що притискає плату зверху (dir=+1 → вистає в +X)
    translate([x, y, lip_z])
        rotate([90, 0, 0])
            linear_extrude(6, center = true)
                polygon(dir > 0
                    ? [[0,0],[0.8,0],[0.8,0.4],[0,1.6]]
                    : [[0,0],[-0.8,0],[-0.8,0.4],[0,1.6]]);
}

module box() {
    difference() {
        union() {
            // підлога: коробка + «крила» зі стовпчиками
            linear_extrude(box_floor) union() {
                translate([-ow/2, -ol/2]) square([ow, ol]);
                hull() for (sx = [-1, 1], sy = [-1, 1])
                    translate([sx*pil_x, sy*pil_y]) circle(d = pil_d + 2);
                // «вушка» під кейхоли
                for (sx = [-1, 1])
                    translate([sx > 0 ? pil_x + 4 : -(pil_x + 4) - 14, -12]) square([14, 24]);
            }
            // зовнішні стінки
            difference() {
                translate([-ow/2, -ol/2, 0]) cube([ow, ol, box_h]);
                translate([-iw/2, -il/2, box_floor]) cube([iw, il, box_h]);
            }
            // перегородка
            translate([x_e0 + pw_e, -il/2, 0]) cube([part_t, il, box_h]);
            // п'єдестали під плати (краї плат лишаються вільними для пайки)
            translate([x_e0 + pw_e/2 - (esp_W-4)/2, -(esp_L-6)/2, box_floor - 0.01])
                cube([esp_W - 4, esp_L - 6, ledge + 0.01]);
            translate([x_s0 + pw_s/2 - 2.5, -(shf_L-5)/2, box_floor - 0.01])
                cube([5, shf_L - 5, ledge + 0.01]);
            // фіксуючі язички
            lip(x_e0, +1, 0);
            lip(x_e0 + pw_e, -1, 0);
            lip(x_s0, +1, 0);
            lip(x_s0 + pw_s, -1, 0);
            // стовпчики під гвинти кришки
            for (sx = [-1, 1], sy = [-1, 1])
                translate([sx*pil_x, sy*pil_y, 0]) cylinder(d = pil_d, h = box_h);
        }
        // нижній торець: проріз під USB-C кабель (колонка ESP)
        translate([x_e0 + pw_e/2 - usb_w/2, -ol/2 - 1, box_floor + 2.5])
            cube([usb_w, box_wall + 2, usb_h]);
        // нижній торець: отвір під проводи живлення (колонка перетворювача)
        translate([x_s0 + pw_s/2 - pwr_w/2, -ol/2 - 1, box_floor + 2])
            cube([pwr_w, box_wall + 2, pwr_h]);
        // отвори під саморізи в стовпчиках
        for (sx = [-1, 1], sy = [-1, 1])
            translate([sx*pil_x, sy*pil_y, box_h - 13])
                cylinder(d = pilot, h = 14);
        // кейхоли в «крилах»
        for (sx = [-1, 1]) {
            translate([sx*key_x, key_y0, -1]) cylinder(d = key_head, h = box_floor + 2);
            hull() {
                translate([sx*key_x, key_y0, -1]) cylinder(d = key_slot, h = box_floor + 2);
                translate([sx*key_x, key_y0 + key_len, -1]) cylinder(d = key_slot, h = box_floor + 2);
            }
        }
    }
}

// =============== ВИБІР ЧАСТИНИ ===============
if (part == "shell") shell();
else if (part == "cover") cover();
else if (part == "box") box();
else {
    color("lightskyblue", 0.5) shell();
    color("white") translate([0, 0, depth - cover_t]) cover();
    // перевернута коробка (дно – до стіни, тобто зверху в системі корпусу)
    color("orange") translate([0, 0, depth + box_h]) mirror([0, 0, 1]) box();
}
