# 复赛目标与参赛方式

**编写一套策略协同控制侦察、突击和重装三辆坦克，在 10 张固定赛图上守住己方防御塔，同时进攻对方防御塔。** 已报名队伍都可练习、联机并参加日常 PvP Elo 排名。**PvP Elo 榜仅用于日常测评和切磋。** 正式全量测评由最终确认晋级的 32 支队伍参加，决赛晋级名额仅依据这七轮的加权成绩确定。

## 先做什么

1. **试打。** 用原参赛账号登录选手中心。可以开人机房练手或与队友联机，再用 SDK 调试自己的策略。[自建房与键鼠操作](/semifinal/docs#guide/section-2) · [SDK 新手教程](/semifinal/docs#tutorial)
2. **提交。** 队长、队员均可上传策略 ZIP 并设置日常出战版本。晋级队伍由队长另行提交正式测评版本，锁版后由程序操控三辆坦克。[打包、提交与换版](/semifinal/docs#guide/section-3) · [正式测评运行协议](/semifinal/docs#protocol/section-6)
3. **核对时间。** 12 月 10 日至 12 日用于迭代。12 月 13 日至 18 日每天 **00:00** 锁版测一轮，12 月 19 日 **20:00** 锁榜并用当时的正式测评版本进行第七轮。以上为北京时间。[正式测评赛程与锁版规则](/semifinal/docs#rules/section-4)

## 一场怎么打

- **小局。** 最长 120 秒。先摧毁对方防御塔的一方获胜，超时比防御塔剩余耐久。[小局胜负](/semifinal/docs#rules/section-1) · [防御塔耐久与锁血](/semifinal/docs#task/section-1)
- **BO11。** PvP 和正式测评每场逐局换边，先赢 6 局者胜。打满 11 局，先比胜局，再比对敌车造成的累计实际伤害。[系列赛胜负](/semifinal/docs#rules/section-2) · [地图池与预览](/semifinal/docs#task/section-3-3)
- **三辆坦克。** 侦察视野更大、有护盾，突击负责正面交火、可双发连射，重装负责越墙炮击和烟雾掩护。三车都能加速。[基础属性](/semifinal/docs#task/section-2-1) · [炮弹射程与伤害](/semifinal/docs#task/section-2-3) · [技能与冷却](/semifinal/docs#task/section-2-4)
- **场上资源。** 队伍共享视野，草丛和烟雾可以遮蔽，热成像可以破除遮蔽。地图含普通补给和可击毁的红蓝补给站。[视野判定](/semifinal/docs#task/section-3-1) · [道具与补给站](/semifinal/docs#task/section-4)

## 成绩怎么算

- **自建房**用于练习。**日常 PvP 积分房**从 1500 Elo 起步，整场赛果决定加扣分方向，小局胜场差参与调整幅度。[Elo 公式与算例](/semifinal/docs#rules/section-3)
- **正式测评**每队每轮和其他 31 队各打一场。系列赛赢得 1 分，打平得 0.5 分，正常完赛的负方每赢 1 小局得 1/12 分。后一轮权重是前一轮的 1.25 倍，末轮约占 25.31%。[日分、权重与总分公式](/semifinal/docs#rules/section-4-2) · [同分处理](/semifinal/docs#rules/section-4-3) · [测评异常](/semifinal/docs#rules/section-4-4)
