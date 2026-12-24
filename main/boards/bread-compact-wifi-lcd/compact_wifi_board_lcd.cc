from libs.PipeLine import PipeLine
from libs.AIBase import AIBase
from libs.AI2D import Ai2d
from ybUtils.YbUart import YbUart
from media.media import *
import nncase_runtime as nn
import ulab.numpy as np
import time, gc, sys, aidemo

uart = YbUart(baudrate=115200)

class FaceDetectionApp(AIBase):
    def __init__(self, kmodel_path, model_input_size, anchors, confidence_threshold=0.65, nms_threshold=0.2, rgb888p_size=[640, 480], display_size=[640, 480], debug_mode=0):
        super().__init__(kmodel_path, model_input_size, rgb888p_size, debug_mode)
        self.model_input_size = model_input_size
        self.confidence_threshold = confidence_threshold
        self.nms_threshold = nms_threshold
        self.anchors = anchors
        self.rgb888p_size = [ALIGN_UP(rgb888p_size[0], 16), rgb888p_size[1]]
        self.ai2d = Ai2d(debug_mode)
        self.ai2d.set_ai2d_dtype(nn.ai2d_format.NCHW_FMT, nn.ai2d_format.NCHW_FMT, np.uint8, np.uint8)

    def config_preprocess(self, input_image_size=None):
        ai2d_input_size = input_image_size if input_image_size else self.rgb888p_size
        dst_w, dst_h = self.model_input_size[0], self.model_input_size[1]
        ratio = min(dst_w / self.rgb888p_size[0], dst_h / self.rgb888p_size[1])
        new_w, new_h = int(ratio * self.rgb888p_size[0]), int(ratio * self.rgb888p_size[1])
        dw, dh = (dst_w - new_w) / 2, (dst_h - new_h) / 2
        self.ai2d.pad([0, 0, 0, 0, 0, int(round(dh * 2 + 0.1)), 0, int(round(dw * 2 - 0.1))], 0, [104, 117, 123])
        self.ai2d.resize(nn.interp_method.tf_bilinear, nn.interp_mode.half_pixel)
        self.ai2d.build([1, 3, ai2d_input_size[1], ai2d_input_size[0]], [1, 3, self.model_input_size[1], self.model_input_size[0]])

    def postprocess(self, results):
        post_ret = aidemo.face_det_post_process(self.confidence_threshold, self.nms_threshold, self.model_input_size[1], self.anchors, self.rgb888p_size, results)
        return post_ret[0] if len(post_ret) > 0 else post_ret

if __name__ == "__main__":
    anchors = np.fromfile("/sdcard/utils/prior_data_320.bin", dtype=np.float).reshape((4200, 4))
    pl = PipeLine(rgb888p_size=[640, 480], display_size=[640, 480], display_mode="virt")
    pl.create()

    face_det = FaceDetectionApp("/sdcard/kmodel/face_detection_320.kmodel", [320, 320], anchors)
    face_det.config_preprocess()

    t_face = t_dekat = t_berdiri = t_lintas = t_ramai = t_arahan = 0
    zon_sebelum = "TENGAH"
    sah = 0

    try:
        while True:
            img = pl.get_frame()
            pl.osd_img.clear()
            now = time.ticks_ms()

            # Garisan zon kiri (240) & kanan (400) untuk elak gangguan melintas palsu
            pl.osd_img.draw_line(240, 0, 240, 480, color=(255, 255, 255, 0), thickness=1)
            pl.osd_img.draw_line(400, 0, 400, 480, color=(255, 255, 255, 0), thickness=1)

            res = face_det.run(img)

            if len(res) > 0:
                sah += 1
                jumlah = len(res)

                for d in res:
                    bx1, by1, bx2, by2 = int(d[0]), int(d[1]), int(d[2]), int(d[3])
                    pl.osd_img.draw_rectangle(bx1, by1, bx2 - bx1, by2 - by1, color=(255, 255, 255, 0), thickness=2)

                wj = max(res, key=lambda d: (d[2] - d[0]) * (d[3] - d[1]))
                x1, y1, x2, y2 = int(wj[0]), int(wj[1]), int(wj[2]), int(wj[3])
                w, h = x2 - x1, y2 - y1
                cx, cy = x1 + (w // 2), y1 + (h // 2)

                pl.osd_img.draw_rectangle(x1, y1, w, h, color=(255, 0, 255, 0), thickness=4)
                pl.osd_img.draw_circle(cx, cy, 5, color=(255, 255, 0, 0), thickness=2, fill=True)

                zon_semasa = zon_sebelum
                if cx < 240:
                    zon_semasa = "KIRI"
                elif cx > 400:
                    zon_semasa = "KANAN"

                # Papar data langsung di penjuru kiri atas skrin
                pl.osd_img.draw_string_advanced(10, 10, 22, f"Bil: {jumlah} | Sah: {sah} | Zon: {zon_semasa}", color=(255, 0, 255, 0))
                pl.osd_img.draw_string_advanced(10, 36, 22, f"Muka W:{w} H:{h} | X:{cx} Y:{cy}", color=(255, 0, 200, 255))

                if sah >= 4:
                    # 1. Hantar koordinat anak mata OLED (setiap 150ms)
                    if time.ticks_diff(now, t_face) > 150:
                        t_face = now
                        uart.send(f"$FACE,{cx},{cy},{w},{h}#")

                    # Jeda global 2.5 saat antara arahan utama supaya tidak bertindih
                    if time.ticks_diff(now, t_arahan) > 2500:
                        # 2. Muka Sangat Dekat -> Senyum + Dongak
                        if (w > 210 or h > 230) and time.ticks_diff(now, t_dekat) > 6000:
                            t_dekat = t_arahan = now
                            pl.osd_img.draw_string_advanced(10, 68, 28, "AKSI: DEKAT!", color=(255, 255, 0, 0))
                            uart.send("$DEKAT#")

                        # 3. Ramai Tetamu (>= 2 muka) -> Sapa semua
                        elif jumlah >= 2 and time.ticks_diff(now, t_ramai) > 15000:
                            t_ramai = t_arahan = now
                            pl.osd_img.draw_string_advanced(10, 68, 28, f"AKSI: RAMAI ({jumlah})!", color=(255, 0, 255, 255))
                            uart.send(f"$RAMAI,{jumlah}#")

                        # 4. Melintas Penuh (Kiri <240 ke Kanan >400 atau sebaliknya)
                        elif ((zon_sebelum == "KIRI" and zon_semasa == "KANAN") or (zon_sebelum == "KANAN" and zon_semasa == "KIRI")) and time.ticks_diff(now, t_lintas) > 8000:
                            t_lintas = t_arahan = now
                            pl.osd_img.draw_string_advanced(10, 68, 28, "AKSI: MELINTAS!", color=(255, 0, 255, 255))
                            uart.send("$MELINTAS#")

                        # 5. Berdiri / Duduk Stabil di Hadapan (>= 12 bingkai)
                        elif sah >= 12 and (55 <= w <= 210) and time.ticks_diff(now, t_berdiri) > 12000:
                            t_berdiri = t_arahan = now
                            pl.osd_img.draw_string_advanced(10, 68, 28, "AKSI: BERDIRI!", color=(255, 0, 200, 255))
                            uart.send("$BERDIRI#")

                    if zon_semasa != "TENGAH":
                        zon_sebelum = zon_semasa
            else:
                sah = 0
                zon_sebelum = "TENGAH"
                pl.osd_img.draw_string_advanced(10, 10, 24, "Sedia: Mencari Wajah...", color=(255, 255, 255, 0))

            pl.show_image()
            gc.collect()
            time.sleep_ms(15)
    except Exception as e:
        sys.print_exception(e)
    finally:
        face_det.deinit()
        pl.destroy()
