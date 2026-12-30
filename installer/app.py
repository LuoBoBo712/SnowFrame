# SPDX-License-Identifier: GPL-3.0-only
"""SnowFrame Windows installer. The UI never flashes on launch."""
import ctypes
import io
import os
from pathlib import Path
import queue
import sys
import threading
import tkinter as tk
from tkinter import filedialog, messagebox, ttk

from PIL import Image, ImageTk
import engine

ROOT = Path(getattr(sys, "_MEIPASS", Path(__file__).resolve().parents[1]))
PAYLOAD = ROOT / ("payload" if getattr(sys, 'frozen', False) else "dist/payload")
SCENE_SOURCE = ROOT / "scenes"
COUNT = len(engine.SCENES)
BACKUPS = Path(os.environ.get("LOCALAPPDATA", str(Path.home()))) / "SnowFrame" / "Backups"
NAVY, FG, SOFT, BLUE = "#091322", "#edf5ff", "#a6b7ce", "#75d9ff"
PANEL = "#112036"
FONT = "Microsoft YaHei UI"


class App:
    def __init__(self, window, self_test=False):
        self.window = w = window
        self.busy = False
        self.device = None
        self.events = queue.Queue()
        w.title("SnowFrame    /    雪山画框部署工具")
        w.configure(bg=NAVY)
        w.resizable(False, False)
        w.protocol("WM_DELETE_WINDOW", self.close)
        scale = min(w.winfo_fpixels("1i")/96, w.winfo_screenwidth()/930, w.winfo_screenheight()/650)
        self.px = lambda v: int(round(v*scale))
        px = self.px
        w.tk.call("tk", "scaling", 96/72*scale)
        self.picture = ImageTk.PhotoImage(Image.open(ROOT/"docs/predawn-red.png").resize((px(317),)*2, Image.Resampling.LANCZOS))
        w.iconphoto(True, self.picture)
        left = tk.Frame(w,bg=NAVY)
        left.grid(row=0,column=0,padx=(px(30),px(13)),pady=px(28), sticky="n")
        right = tk.Frame(w,bg=NAVY)
        right.grid(row=0,column=1,padx=(px(14),px(32)),pady=px(29), sticky="n")
        def label(host, text, size, color=FG, weight="normal", **kw):
            return tk.Label(host,text=text,bg=NAVY,fg=color,font=(FONT,-px(size),weight),
                            anchor="w",justify="left",bd=0,**kw)
        label(left,f"S N O W F R A M E     /     {engine.VERSION}",14,BLUE,"bold").pack(fill="x",pady=(0,px(19)))
        tk.Label(left,image=self.picture,bg=NAVY,bd=0).pack()
        label(left,"梅里雪山   ·   卡瓦格博东壁",16,FG,"bold").pack(fill="x",pady=(px(14),px(4)))
        label(left,"板载场景    /    480 × 480",13,SOFT).pack(fill="x")
        self.export_button = tk.Button(left,text="导出 TF 场景",bg=PANEL,fg=BLUE,relief="flat",
            activebackground="#1f3550",activeforeground=FG,font=(FONT,-px(15),"bold"),
            pady=px(7),command=self.choose_export,cursor="hand2")
        self.export_button.pack(fill="x",pady=(px(18),px(6)))
        label(left,f"用读卡器添加 {COUNT} 个山景，建议预留 45 MB。",13,SOFT,
              wraplength=px(317)).pack(fill="x")
        label(right,"安装雪山画框",27,FG,"bold").pack(fill="x")
        label(right,"Waveshare ESP32-S3-Touch-AMOLED-2.16",16,SOFT).pack(fill="x",pady=(px(6),px(16)))
        self.status = label(right,"",16,BLUE,"bold",wraplength=px(420))
        self.status.pack(fill="x")
        self.tip = label(right,"",14,SOFT,wraplength=px(425))
        self.tip.pack(fill="x",pady=(px(4),px(10)))
        label(right,"安装后默认显示梅里雪山，无需插卡。",14,FG).pack(fill="x",pady=(px(5),px(12)))
        self.start = tk.Button(right,text="一键安装",state="disabled",bg=BLUE,fg=NAVY,activebackground="#b1eaff",
                      relief="flat",font=(FONT,-px(17),"bold"),pady=px(9),command=self.go,cursor="hand2")
        self.start.pack(fill="x")
        style = ttk.Style(w)
        style.theme_use("clam")
        style.configure("Horizontal.TProgressbar",background=BLUE,troughcolor=PANEL,borderwidth=0,
                        lightcolor=BLUE,darkcolor=BLUE)
        self.bar = ttk.Progressbar(right, length=px(415))
        self.bar.pack(fill="x",pady=(px(12),px(8)))
        self.output = tk.Text(right,bg=PANEL,fg=SOFT,bd=0,width=1,height=5,wrap="char",
                             padx=px(12),pady=px(8),font=(FONT,-px(13)),state="disabled")
        self.output.pack(fill="x")
        tk.Button(right,text="许可与第三方声明",font=(FONT,-px(13)),fg=SOFT,bg=NAVY,
                  activebackground=NAVY,activeforeground=BLUE,bd=0,cursor="hand2",
                  command=self.licenses).pack(anchor="w",pady=(px(7),0))
        self.log("首次安装会替换板上系统。原系统备份仅保存在本机。")
        self.log("相同分区升级保留亮度和已记住的 Wi-Fi。")
        self.log("USB 安装只更新开发板。导出场景时需手动选择文件夹。")
        if not self_test:
            self.refresh()
            self.poll()

    def licenses(self):
        win = tk.Toplevel(self.window,bg=NAVY)
        win.title("SnowFrame   /   开源与许可")
        box = tk.Text(win,bg=PANEL,fg=FG,wrap="word",width=85,height=28,font=(FONT,10))
        scroll = ttk.Scrollbar(win,command=box.yview)
        scroll.pack(side="right",fill="y")
        box.configure(yscrollcommand=scroll.set)
        box.pack(fill="both",expand=True)
        box.insert("end",(PAYLOAD/"notices.txt").read_text("utf8"))
        box.configure(state="disabled")

    def close(self):
        if self.busy:
            messagebox.showinfo("正在处理","请等待校验完成，期间不要拔线或移除存储卡。")
        else:
            self.window.destroy()

    def log(self, text):
        self.output.config(state="normal")
        self.output.insert("end",text+"\n")
        self.output.see("end")
        self.output.config(state="disabled")

    def refresh(self):
        if not self.busy:
            try:
                self.device = engine.identity()
                self.status.config(text=self.device[0]+"    ·    检测到 Espressif USB",fg=BLUE)
                self.tip.config(text="请确认是上方型号。仅凭 USB 无法区分不同的屏幕和主板。")
                self.start.config(state="normal")
            except Exception as exc:
                self.device = None
                self.status.config(text="等待连接",fg="#ffd398")
                self.tip.config(text=str(exc)[:105])
                self.start.config(state="disabled")
        self.window.after(1350,self.refresh)

    def lock(self):
        self.busy = True
        self.bar["value"] = 0
        self.start.config(state="disabled")
        self.export_button.config(state="disabled")

    def choose_export(self):
        if self.busy:
            return
        folder = filedialog.askdirectory(parent=self.window, mustexist=True,
            title="选择读卡器内的 FAT32 卡根目录，或先导出到本机文件夹")
        if not folder:
            return
        if not messagebox.askokcancel("导出 TF 场景",
                f"准备将贡嘎、珠峰等 {COUNT} 个场景写入\n{folder}\n\n"
                "GRCLOSE.BIN、GRWIDE.BIN、W04.BIN 至 W31.BIN\n\n"
                "已有同名文件不会被覆盖。若导出到本机，请再将这些文件复制到 FAT32 卡根目录。",
                default="cancel",parent=self.window):
            return
        self.lock()
        self.status.config(text="正在导出场景",fg=BLUE)
        self.tip.config(text="先检查同名文件，再逐个写入并校验。请勿移除读卡器。")
        threading.Thread(target=self.export,args=(Path(folder),),daemon=False).start()

    def export(self, destination):
        try:
            count = engine.export_scenes(PAYLOAD, SCENE_SOURCE, destination,
                                         lambda p: self.events.put(("progress", p)))
        except Exception as exc:
            self.events.put(("export_error","请检查所选目录和剩余空间。\n"+str(exc)[:280]))
            return
        self.events.put(("export_ok", f"新建 {count} 个文件，{COUNT} 个场景均已校验。\n{destination}\n\n"
                         "请确保文件都在 FAT32 卡根目录。安全弹出卡后，在画框关机时插卡，开机后左滑选景。"))

    def go(self):
        if self.busy or self.device is None:
            return
        target = self.device
        if not messagebox.askokcancel("核对实物型号",
            f"请确认 {target[0]} 是微雪 ESP32-S3-Touch-AMOLED-2.16\n480 × 480，16 MB Flash，8 MB PSRAM。\n\n"
            "安装将替换当前固件。首次安装或引导不匹配会先备份整片 Flash，新分区会初始化设置。备份可能包含网络凭据，请勿分享。\n\n"
            f"本地备份目录\n{BACKUPS}\n\n确认型号正确并继续？",default="cancel"):
            return
        self.lock()
        self.start.config(text="正在安装…")
        self.status.config(text="安装中    /    请勿断电",fg=BLUE)
        self.tip.config(text="结束后画框会自动重启。")
        threading.Thread(target=self.run,args=(target,),daemon=False).start()

    def run(self, target):
        log = lambda s: self.events.put(("log",s))
        progress = lambda p: self.events.put(("progress",p))
        try:
            engine.deploy(target,PAYLOAD,BACKUPS,log,progress)
        except Exception as exc:
            self.events.put(("error","未完成部署，请核对连接再重试。\n"+str(exc)[:280]))
            return
        try:
            msg = engine.confirm(target)
        except Exception as exc:
            msg = "固件校验通过，启动或 TF 状态待确认。\n"+str(exc)[:200]
        self.events.put(("ok",msg))

    def poll(self):
        while not self.events.empty():
            what, data = self.events.get()
            if what=="log":
                self.log(data)
            elif what=="progress":
                self.bar["value"] = data
            else:
                self.busy = False
                self.start.config(state="normal" if self.device else "disabled",text="一键安装")
                self.export_button.config(state="normal")
                self.log(data)
                if what in ("ok", "export_ok"):
                    self.bar["value"] = 100
                    messagebox.showinfo("导出校验通过" if what=="export_ok" else "写入校验通过",data)
                else:
                    messagebox.showerror("导出未完成" if what=="export_error" else "安装未完成",data)
        self.window.after(90,self.poll)


def main():
    if sys.stdout is None:
        sys.stdout = io.StringIO()
    if sys.stderr is None:
        sys.stderr = io.StringIO()
    if os.name=="nt":
        ctypes.windll.user32.SetProcessDPIAware()
    test = sys.argv[1:]==["--self-test"]
    try:
        engine.images(PAYLOAD)
        engine.scenes(PAYLOAD, SCENE_SOURCE)
        if test:
            from esptool.loader import StubFlasher
            assert StubFlasher("ESP32-S3").text
            assert (PAYLOAD/"notices.txt").stat().st_size>35000
            if getattr(sys, "frozen", False):
                assert {p.name for p in SCENE_SOURCE.iterdir()} == set(engine.SCENES)
        root = tk.Tk()
        if test:
            root.withdraw()
        app = App(root, self_test=test)
        if test:
            root.update_idletasks()
            assert app.picture.width()>0
            assert app.export_button.cget("state") == "normal"
            assert app.start.cget("state") == "disabled"
            root.destroy()
            return 0
        root.mainloop()
        return 0
    except Exception as exc:
        if not test:
            messagebox.showerror("无法启动",str(exc))
        else:
            import traceback
            traceback.print_exc()
        return 1


if __name__ == "__main__":
    sys.exit(main())
