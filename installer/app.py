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
from tkinter import messagebox, ttk

from PIL import Image, ImageTk
import engine

ROOT = Path(getattr(sys, "_MEIPASS", Path(__file__).resolve().parents[1]))
PAYLOAD = ROOT / ("payload" if getattr(sys, 'frozen', False) else "dist/payload")
BACKUPS = Path(os.environ.get("LOCALAPPDATA", str(Path.home()))) / "SnowFrame" / "Backups"
NAVY, FG, SOFT, BLUE = "#091322", "#edf5ff", "#a6b7ce", "#75d9ff"
PANEL = "#112036"
FONT = "Microsoft YaHei UI"


class App:
    def __init__(self, window):
        self.window = w = window
        self.busy = False
        self.events = queue.Queue()
        w.title("SnowFrame    /    雪山画框部署工具")
        w.configure(bg=NAVY)
        w.resizable(False, False)
        w.protocol("WM_DELETE_WINDOW", self.close)
        scale = min(w.winfo_fpixels("1i")/96, w.winfo_screenwidth()/930, w.winfo_screenheight()/620)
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
        label(left,"S N O W F R A M E     /     0.32",14,BLUE,"bold").pack(fill="x",pady=(0,px(19)))
        tk.Label(left,image=self.picture,bg=NAVY,bd=0).pack()
        label(left,"梅里雪山   ·   卡瓦格博东壁",16,FG,"bold").pack(fill="x",pady=(px(14),px(4)))
        label(left,"晨光模拟    /    480 × 480",13,SOFT).pack(fill="x")
        label(right,"安装雪山画框",27,FG,"bold").pack(fill="x")
        label(right,"Waveshare ESP32-S3-Touch-AMOLED-2.16",16,SOFT).pack(fill="x",pady=(px(6),px(16)))
        self.status = label(right,"",16,BLUE,"bold",wraplength=px(420))
        self.status.pack(fill="x")
        self.tip = label(right,"",14,SOFT,wraplength=px(425))
        self.tip.pack(fill="x",pady=(px(4),px(10)))
        self.tf = tk.BooleanVar(value=True)
        self.check = tk.Checkbutton(right, text="有 TF 卡时补齐梅里和贡嘎远景",variable=self.tf,
                    selectcolor=PANEL,bg=NAVY,fg=FG,activebackground=NAVY,activeforeground=BLUE,
                    font=(FONT,-px(15)),anchor="w",bd=0,highlightthickness=0)
        self.check.pack(fill="x")
        label(right,"不覆盖同名场景，不格式化卡。安装期间请保持 USB 连接。",13,SOFT).pack(fill="x",pady=(px(3),px(12)))
        self.start = tk.Button(right,text="一键安装",bg=BLUE,fg=NAVY,activebackground="#b1eaff",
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
        self.log("已安装相同分区的画框会保留亮度、联网和视角设置。")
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
            messagebox.showinfo("正在部署","请等待校验完成，期间不要拔线。")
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
                self.status.config(text="等待连接",fg="#ffd398")
                self.tip.config(text=str(exc)[:105])
                self.start.config(state="disabled")
        self.window.after(1350,self.refresh)

    def go(self):
        if self.busy:
            return
        target = self.device
        if not messagebox.askokcancel("核对实物型号",
            f"请确认 {target[0]} 是微雪 ESP32-S3-Touch-AMOLED-2.16\n480 × 480，16 MB Flash，8 MB PSRAM。\n\n"
            "安装将替换当前固件。首次安装或引导不匹配会先备份整片 Flash，新分区会初始化设置。备份可能包含网络凭据，请勿分享。\n\n"
            f"本地备份目录\n{BACKUPS}\n\n确认型号正确并继续？",default="cancel"):
            return
        self.busy = True
        self.start.config(state="disabled",text="正在安装…")
        self.check.config(state="disabled")
        self.status.config(text="安装中    /    请勿断电",fg=BLUE)
        self.tip.config(text="结束后画框会自动重启。")
        self.bar["value"] = 0
        threading.Thread(target=self.run,args=(target,self.tf.get()),daemon=False).start()

    def run(self, target, tf):
        log = lambda s: self.events.put(("log",s))
        progress = lambda p: self.events.put(("progress",p))
        try:
            engine.deploy(target,PAYLOAD,BACKUPS,log,progress)
        except Exception as exc:
            self.events.put(("error","未完成部署，请核对连接再重试。\n"+str(exc)[:280]))
            return
        try:
            msg = engine.confirm(target,tf,log)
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
                self.start.config(state="normal",text="一键安装")
                self.check.config(state="normal")
                self.log(data)
                if what=="ok":
                    self.bar["value"] = 100
                    messagebox.showinfo("写入校验通过",data)
                else:
                    messagebox.showerror("安装未完成",data)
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
        if test:
            from esptool.loader import StubFlasher
            assert StubFlasher("ESP32-S3").text
            assert (PAYLOAD/"notices.txt").stat().st_size>35000
        root = tk.Tk()
        if test:
            root.withdraw()
        app = App(root)
        if test:
            root.update_idletasks()
            assert app.picture.width()>0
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
