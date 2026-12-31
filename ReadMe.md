 # 三角洲魔改Dumper7
作者DFMZ1337 TG@MWPDT

QQ交流群1064321413
1136817461

送你们的元旦礼物 :)

修复了大量结构
但是可能还有极少部分结构有错误，不过也没啥影响
### 在有溜溜梅（LLM）的时代仍耗时了2个星期制作
<div align="center">
  <img src="https://liuliumei.com/upload/2024-04/171429114793145500.png" width="100">
  <img src="https://liuliumei.com/upload/2024-04/171429104585559700.png" width="100">
  <img src="https://liuliumei.com/upload/2024-04/171429109169784000.png" width="100">
  <img src="https://liuliumei.com/upload/2024-04/171429098578031800.png" width="100">
</div>

## 构建方法
### 使用Visual Studio打开slnx

1. 用 VS 2026 打开仓库根目录的 `DFDLLDumper.slnx`
2. 配置选 **Release**，平台选 **x64**
3. 生成 生成解决方案（`Ctrl+Shift+B`）


## 结构修复

三角洲客户端把引擎布局改得跟原版 UE 差别很大，原版 Dumper-7 那套偏移和对象来源全都对不上，这里在 `src/df/DFCompat.cpp` 的 `ApplyOffsets()` 里做了一层适配（Generator 输出格式不变）。

### UObject / UField / UStruct

| 结构 | 成员 | 偏移 |
| --- | --- | --- |
| UObject | Vft / Class / Outer / Name / Index | 0x00 / 0x08 / 0x10 / 0x1C / 0x24 |
| UStruct | Size / MinAlignment / SuperStruct / Children / ChildProperties | 0x40 / 0x50 / 0x48 / 0x58 / 0x70 |
| UField | Next | 0x28 |
| UClass | CastFlags / ClassDefaultObject | 0xE0（动态探测 0xB8~0x140）/ 0x140 |
| UFunction | FunctionFlags | 0x88（动态探测 0x80~0xC0） |
| UEnum | Names | 0x40（动态探测候选 0x40/0x38/0x48/0x30/0x50/0x58/0x60） |

- `UObject::Flags`、`UStruct::StructBaseChain`、`UClass::ImplementedInterfaces`、`UFunction::ExecFunction`、`UEnum::UnderlyingType` 这个客户端没有暴露，统一置 `-1`。
- 成员全部挂在 `FField` 链上（`ChildProperties`），强制 `Settings::Internal::bUseFProperty = true`，否则 `UEStruct::GetProperties()` 会去走空 `UField` 链，生成的 struct 全是 `Pad_NN` 占位。

### FField / FProperty

| 结构 | 成员 | 偏移 |
| --- | --- | --- |
| FField | Vft / Owner / Next / Class / Name / Flags | 0x00 / 0x08 / 0x18 / 0x20 / 0x28 / 0x30 |
| FFieldClass | Name / Id / CastFlags / ClassFlags / SuperClass | 0x00 / 0x08 / 0x10 / 0x18 / 0x20 |
| FProperty | ArrayDim / ElementSize / PropertyFlags / Offset_Internal | 0x38 / 0x3C / 0x48 / 0x54 |

- 各 FProperty 子类的 payload（ByteProperty::Enum、BoolProperty::Base、ObjectProperty::PropertyClass、ClassProperty::MetaClass、StructProperty::Struct、ArrayProperty::Inner、DelegateProperty::SignatureFunction、MapProperty::Base、SetProperty::ElementProp、EnumProperty::Base、FieldPathProperty::FieldClass、OptionalProperty::ValueProperty）全部统一在 **0x90**。
- PropertySizes：DelegateProperty `0x10`、FieldPathProperty `0x20`、MulticastInlineDelegateProperty `0x10`。

### FName / 名称池

- FName：CompIdx `0x00`，Number `0x04`。
- 每个 FNameEntry 的字符串都被 XOR 加密，密钥由长度推出（9 种分支，最终只取 `0x7F` / `0xFF`）；解码时对不可打印字节再试一次 `ch ^ 0x80` 掩码。
- 名称池头部 bit 6..15 是长度（限制 ≤ 64），bit0 表示槽位宽度（宽槽是 `len*2` 字节的字节串，不是 UTF-16），因此按单字节解码而不是两字节一组。
- 名称池布局：`chunk = id >> 18`，`offset = id & 0x3FFFF`，`stride = 2`；只校验 id 0 = `"None"`（相邻 id 会随客户端版本变），名字里的包前缀（如 `/Script/Engine.Actor`）会被剥掉。
- GNames 等 FName 相关的 InSDK 值全部置 0（假对象表在本 DLL、真名池在游戏镜像，一个 int32 镜像相对偏移表达不了两边），要名字走 `DF::ToStr` / `NameW`。

### 对象表

- 客户端没有原版 `FUObjectArray`，直接在 DLL 里放了一个假的头（`ObjectsOffset 0x00` / `NumObjectsOffset 0x08` / `MaxObjectsOffset 0x0C`），GObjects 相对本 DLL 镜像基址。
- 真实对象靠扫描所有可写内存区得到：vtable 在游戏镜像内、Class 指针指向的类自身也有合法 vtable、类 CastFlags（类 +0xE0）非 0 且 < `0x2000000000`、NameId 在 (0, `0x04000000`)、Outer 为 0 或合法指针。
- 对象会随客户端流式加载被释放，`ObjectAt()` 取出前会重新校验 vtable；`IndexOfObject()` 用地址二分查找。
- `SafeObjectPtr()` 给 SuperStruct / Children / ChildProperties / Next 四条链用：目标指针可读、且带游戏镜像内的 vtable 才放行，防止坏链把 dump 崩掉。

### 其它

- `UClass::CastFlags`、`UFunction::FunctionFlags`、`UEnum::Names` 都由 `ProbeClassOffsets` / `ProbeFunctionOffsets` / `ProbeEnumOffsets` 从活数据里现场探测，不写死版本常数。
- 生成的 SDK 里 `InSDKUtils::GetImageBase()` 改为返回承载假对象表的 DLL 模块句柄，而不是宿主进程。
- 访问错误用 VEH + `__try/__except` 兜住（`g_GuardDepth` 是 thread_local，异常保护只影响调用线程，不会把 dump 线程带走）。


## 使用此项目即可在咸鱼圈大米
<div align="center">
  <img src=".\xianyu.jpg" width="300">  
  <br>值得注意的是笔者与此人居然有共同群聊
</div>
<div align="center">
  <img src=".\quandami.jpg" width="300">  
  <br>圈大米
  <br>这个不是上面那个人
</div>

# 以下是雅文鉴赏
## 《易语言牛逼》
<div align="center">
  <img src=".\EPLNB.jpg" width="300">  
  <h4>笔者认为此人是认为市面上没有易语言写的外挂以为易语言具有稳定性，易语言吊打C plusplus</h4>
  <h4>以为其稳定性是关乎于其使用的编程语言（我们辅助采用易语言编写，完美避免被检测）</h4>
  然后又说“我们是基于虚拟化技术开发的内核cheat”“并非易语言”
  笔者认为此人是脑子被吴涛操坏了导致的能说出驴唇不对马嘴的言论

  “我们辅助采用易语言编写，完美避免被检测” “并非易语言”
</div>



# thanks：
## Bai.
<div align="center">
  <img src=".\weishabuganxiewo.png" width="300">  
  快来感谢我！
</div>
<div align="center">
  <img src=".\weishaganxieni.jpg" width="300">  
  <br>为啥感谢你？！。
</div>
<div align="center">
  <img src=".\wozhidaodumper7wohaoniubinikuaiganxiewo.jpg" width="300">  
  <br>你应该感谢我！，。对我感恩戴德。
  <img src=".\wuyu.png" width="30">  
</div>
