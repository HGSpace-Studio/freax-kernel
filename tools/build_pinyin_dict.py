#!/usr/bin/env python3
"""Build the Freax pinyin candidate dictionary from host libime/OpenCC data.

Sources:
  * libime/fcitx pinyin dictionary (`sc.dict`, decoded with libime_pinyindict)
  * OpenCC jieba word frequency dictionary (`jieba.dict.utf8`)

Output is a sorted key<TAB>cand1|cand2|... table read by usr/lib/pinyin.c.
Only common words (top frequency) and single Chinese characters are kept so
the image stays small.
"""
import argparse
import os
import subprocess
import sys
import tempfile
from collections import defaultdict

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT_OUT = os.path.join(ROOT, "usr", "share", "pinyin", "dict")
LIBIME_SRC = "/usr/share/libime/sc.dict"
JIEBA = "/usr/share/opencc/jieba_dict/jieba.dict.utf8"

# Manually prioritised everyday phrases/characters.  These get top priority
# when they share a pinyin key with dictionary homophones.
# Boost a few ambiguous single characters where raw word frequency from the
# general corpus is a poor standalone-typing default.
CHAR_BOOST = {
    "国": 80000, "行": 22000, "性": 22000, "明": 22000, "门": 30000,
    "关": 20000, "请": 30000, "爱": 20000, "你": 20000, "我": 20000,
    "是": 20000, "好": 15000, "天": 10000, "人": 10000, "中": 10000,
}

PRIORITY = """
国 爱 你 好 我 是 中 人 的 了 在 有 不 这 个 们 来 上 大 为 和 到 以 说 时
要 就 出 会 可 也 对 生 能 而 子 得 于 着 下 自 之 年 过 发 后 作 里 用 道 行 所
然 家 种 事 成 方 多 经 么 去 法 学 如 都 同 现 当 没 动 面 起 看 定 天 分 还 进
小 部 其 些 主 样 理 心 本 前 开 但 因 只 从 想 实 日 军 者 意 无 力 与 长 把 机
十 民 第 公 此 已 工 使 情 明 性 知 全 三 又 关 点 正 业 外 将 两 高 间 由 问 很
最 重 并 物 手 应 向 头 文 体 相 见 利 二 等 产 或 新 己 制 身 果 加 西 月 话 合
回 特 代 内 信 表 化 老 给 世 位 次 度 门 任 常 先 海 通 教 儿 原 东 声 提 立 及
比 员 解 水 名 真 论 处 走 义 各 入 几 口 认 条 平 系 气 题 活 更 别 打 女 变 四
神 总 何 电 数 安 少 报 才 结 反 受 目 太 量 再 感 建 务 做 接 必 场 件 计 管 期
市 直 德 资 命 山 金 指 克 许 统 区 保 至 队 形 社 便 空 决 治 展 马 科 司 五 基
眼 书 非 则 听 白 却 界 达 光 放 强 即 像 难 且 权 思 王 象 完 设 式 色 路 记 南
品 住 告 类 求 据 程 北 边 张 该 交 规 万 取 拉 格 望 觉 术 领 共 确 传 师 观 清
今 切 院 让 识 候 带 导 争 运 笑 飞 风 步 改 收 根 干 造 言 联 持 组 每 济 车 亲
极 林 服 快 办 议 往 元 英 士 证 近 失 转 夫 令 准 布 始 怎 呢 存 未 远 叫 台 单
影 具 罗 字 击 流 备 兵 连 调 深 商 算 质 团 集 百 需 价 花 党 华 城 石 级 整 府
离 况 亚 请 技 际 约 示 复 病 息 究 线 似 官 火 断 精 满 支 视 消 越 器 容 照 须
九 增 研 写 称 企 八 功 吗 包 片 史 委 乎 查 轻 易 早 曾 除 农 找 装 广 显 吧 啊
超 免 压 银 买 养 岁 航 优 怪 香 田 铁 左 右 份 穿 艺 背 草 脚 概 块 敢 守 酒 岛
户 洋 哥 胡 款 靠 评 版 宝 座 景 顾 弟 登 货 母 姐 妹 夫 妻 儿 女 爸 爷 奶 谢 请
问 对 起 系 等 吗 呀 吧 呢 哦 嗯 啦 哇 谁 哪 里 每 样 俩 您 咱 它的 它们
""".split()

PRIORITY = """
你好 您好 我是 你是 他是 她是 它是 我们 你们 他们 她们 自己 什么 怎么
星期一 星期二 星期三 星期四 星期五 星期六 星期日 星期天 星期几 周末
今年 去年 明年 上午 下午 晚上 早上 中午 现在 刚才 以后 以前 时候
喜欢 学习 工作 休息 吃饭 喝水 睡觉 起床 回家 出门 开车 坐车 上班 下班
请问 谢谢 谢谢你 不客气 对不起 没关系 再见 晚安 早安 早上好 晚上好 你好吗
我很好 请稍等 没问题 好的 知道了 明白了 什么意思 多少钱 在哪里 怎么办
为什么 怎么样 什么时候 哪里 这里 那里 这个 那个 这些 那些 哪个 谁
拼音 输入法 键盘 输入 输出 文字 中文 英文 窗口 按钮 鼠标 屏幕 桌面
文件 文件夹 计算机 电脑 手机 软件 硬件 程序 应用 系统 网络 浏览器
新闻 天气 温度 下雨 下雪 晴天 阴天 照片 图片 视频 音乐 声音 电影
游戏 地图 邮件 消息 电话 联系 地址 名字 密码 账号 登录 注册 退出
保存 打开 关闭 新建 删除 复制 粘贴 剪切 重命名 刷新 搜索 查找 帮助
设置 控制面板 任务管理器 资源监视器 设备管理器 事件查看器 磁盘管理
软件商店 日历 时钟 计算器 记事本 画图 播放器 阅读器 商店
生日快乐 新年快乐 春节快乐 身体健康 万事如意 工作顺利 学习进步

为什么 怎么样 可以 没有 知道 中国 中国人 世界 今天 明天 昨天 谢谢 再见
电脑 系统 文件 文件夹 桌面 开始 菜单 设置 应用 程序 软件 硬件 网络
电话 手机 朋友 老师 学生 学校 公司 工作 学习 时间 时候 现在 今天 明天
喜欢 希望 需要 觉得 看到 听到 说话 写字 阅读 输入 输出 保存 打开 关闭
删除 复制 粘贴 重命名 新建 刷新 返回 确定 取消 帮助 关于 版本 更新
安装 卸载 升级 校验 下载 上传 连接 断开 扫描 浏览器 音乐 视频 照片
图片 文档 日志 设备 服务 任务 进程 内存 磁盘 音量 亮度 壁纸 主题
颜色 字体 键盘 鼠标 显示器 扬声器 麦克风 摄像头 蓝牙 无线 有线
安全 天气 日历 时钟 计算器 记事本 画图 阅读器 播放器 商店 控制面板
任务管理器 资源监视器 设备管理器 事件查看器 磁盘管理 软件商店
联系人 管理 用户 密码 登录 退出 重启 关机 锁定 解锁 欢迎 使用
中文 英文 简体 繁体 语言 国家 人民 文化 历史 生活 问题 方法 东西
地方 事情 因为 所以 但是 如果 就是 还是 或者 已经 一起 非常 真的
很好 不错 谢谢 对不起 没关系 请问 欢迎 恭喜 生日快乐 新年快乐
我爱你 我想你 我在 你在 他在 她在 这是 那是 这里 那里 哪里 哪个
这个 那个 这些 那些 一个 一些 一起 没有 不是 不要 不能 不会 不用
可以 可能 应该 必须 一定 当然 虽然 然后 而且 还有 只是 只有 已经
正在 明天见 晚安 早上好 下午好 晚上好 你好吗 我很好 谢谢你 不客气
""".split()


def load_freq(path):
    freq = {}
    with open(path, encoding="utf-8", errors="replace") as handle:
        for line in handle:
            parts = line.split()
            if len(parts) < 2:
                continue
            try:
                value = int(parts[1])
            except ValueError:
                continue
            if value > freq.get(parts[0], 0):
                freq[parts[0]] = value
    return freq


def decode_libime(path):
    tmp = tempfile.NamedTemporaryFile(suffix=".txt", delete=False)
    tmp.close()
    try:
        subprocess.run(["libime_pinyindict", "-d", path, tmp.name],
                       check=True, stdout=subprocess.DEVNULL)
        keys = defaultdict(list)
        with open(tmp.name, encoding="utf-8", errors="replace") as handle:
            for line in handle:
                parts = line.rstrip("\n").split(" ")
                if len(parts) < 2:
                    continue
                word, py = parts[0], parts[1].replace("'", "").lower()
                if not word or not py:
                    continue
                if not all(0x4E00 <= ord(ch) <= 0x9FFF for ch in word):
                    continue
                keys[py].append(word)
        return keys
    finally:
        try:
            os.unlink(tmp.name)
        except OSError:
            pass


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default=DEFAULT_OUT)
    ap.add_argument("--words", type=int, default=38000,
                    help="top jieba words to include")
    args = ap.parse_args()

    freq = load_freq(JIEBA)
    keys_by_py = decode_libime(LIBIME_SRC)
    priority = {}
    for i, word in enumerate(PRIORITY):
        priority[word] = 10**12 - i

    # Select common multi-character words plus every single character that
    # appears in the frequency dictionary (so any syllable has candidates).
    selected = set()
    for word, value in sorted(freq.items(),
                              key=lambda kv: kv[1], reverse=True):
        if len(word) == 1:
            selected.add(word)
        elif 2 <= len(word) <= 6 and args.words > 0:
            selected.add(word)
            args.words -= 1
    selected.update(priority)

    # Invert to pinyin -> candidates with scores.
    out = {}
    for py, words in keys_by_py.items():
        scored = []
        seen = set()
        for word in words:
            if word in seen:
                continue
            if word not in selected and word not in priority:
                continue
            seen.add(word)
            if len(word) == 1:
                score = freq.get(word, 0) + CHAR_BOOST.get(word, 0)
            else:
                score = priority.get(word, freq.get(word, 0))
            if score <= 0:
                continue
            scored.append((score, word))
        if not scored:
            continue
        scored.sort(key=lambda row: (-row[0], row[1]))
        out[py] = [word for _, word in scored[:6]]

    lines = []
    for py in sorted(out):
        cands = out[py]
        if cands:
            lines.append("%s\t%s\n" % (py, "|".join(cands)))
    os.makedirs(os.path.dirname(args.out), exist_ok=True)
    with open(args.out, "w", encoding="utf-8") as handle:
        handle.writelines(lines)
    print("pinyin dict: %s entries=%d bytes=%d keys=%d" %
          (args.out, len(lines), os.path.getsize(args.out), len(out)))
    for key in ("ni", "nihao", "wo", "woshi", "women", "zhongguoren",
                "woshizhongguoren", "shijie", "xiexie", "zaijian",
                "jintian", "mingtian", "diannao", "xitong", "wenjian",
                "ziji", "shenme", "zenme", "weishenme", "keyi", "meiyou",
                "zhidao", "woaini", "bengbuzhu"):
        print("  %-18s %s" % (key, out.get(key)))


if __name__ == "__main__":
    main()
