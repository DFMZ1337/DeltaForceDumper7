 # 三角洲魔改Dumper7
作者DFMZ1337 TG@MWPDT

QQ交流群1064321413
1136817461

南梁群聊。1125207495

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

## 注入方法
你可以使用醉梦（DrunkenDream）的ReverseSword工具进行注入
https://github.com/DrunkenDream/ReverseSword/
可能需要加入他的QQ群聊获取其最新版本。

## 怎么在你的项目使用此dumper导出的sdk？（v1.2）

### 1. 找到导出的文件
注入成功后，导出结果在游戏 `Win64` 目录（例如 `D:\Delta Force\Delta Force\DeltaForce\Binaries\Win64\DeltaForceSDK`）：
- `SDK.hpp`：总入口，包含 `SDK/` 下全部头文件（也可只 include 需要的类文件加快编译）
- `SDK/Basic.hpp`、`SDK/Basic.cpp`：基础结构 + `DFRuntime` 离线运行时（自定位 EXE 基址、FNamePool、GWorld、ProcessEvent，并合成对象表）
- `SDK/Engine_classes.hpp` 等：各类、结构体、枚举声明
- `UnrealContainers.hpp`、`UtfN.hpp`、`NameCollisions.inl`、`PropertyFixup.hpp`
- 同级的 `Mappings/`、`IDAMappings/`、`Dumpspace/`：IDA/ReClass 等用的映射文件
- 导出日志：`DFDLLDumper.log`（与 SDK 同级的游戏运行目录 / DLL 目录）

### 2. 接进自己的项目
1. 把整个 `DeltaForceSDK` 文件夹拷贝到你的项目里（建议放 `ThirdParty/DeltaForceSDK`）。
2. VS 项目属性：平台 **x64**、语言标准 **C++20**（`Basic.hpp` 用到 concepts，必须 `/std:c++20`）。
3. 把 `DeltaForceSDK` 目录加入 **包含目录**（这样 `#include "SDK.hpp"` 能解析 `SDK/...`）。
4. 把 `SDK/Basic.cpp` 加入项目一起编译（`DFRuntime` 的实现在里面；不需要链接 dumper 的 DLL/头文件/任何导出库）。
5. 把生成的 SDK 编译进自己的 DLL/EXE 注入游戏进程后调用即可；SDK 通过 `GetModuleHandleW(nullptr)` + 内存扫描在游戏进程内自定位，不依赖 dumper 的 DLL。

### 3. 示例
```cpp
#include "SDK.hpp"
#include <string>

void Example()
{
    DFRuntime::EnsureInitialized();                 // 首次调用会自定位 EXE 基址、FNamePool 并合成对象表

    uintptr_t  GameBase = DFRuntime::GetGameImageBase();   // 游戏 EXE 基址
    void*      Pool     = DFRuntime::GetNamePool();        // FNamePool
    void*      Objects  = DFRuntime::GetObjectsTable();    // 合成后的 TUObjectArray
    void*      World    = DFRuntime::GetWorld();           // UWorld*（依赖 GWorld 探测）
    void*      PE       = DFRuntime::GetProcessEventFunction();
    uint32_t   PEIdx    = DFRuntime::GetProcessEventIndex();

    // 遍历对象
    for (int32 i = 0; i < SDK::UObject::GObjects->Num(); ++i)
    {
        SDK::UObject* Obj = SDK::UObject::GObjects->GetByIndex(i);
        if (!Obj) continue;
        std::string Name = Obj->GetName();           // 通过 FNamePool 解码
    }

    // 用类名找类 / 用生成好的结构体读字段
    SDK::UClass* PlayerClass = SDK::UObject::FindClassFast("PlayerController");
    // ... 例如 UObject::ProcessEvent(Function, Params) 内部会走 DFRuntime
}
```
说明：
- `DFRuntime::*` 接口声明在 `SDK/Basic.hpp`，实现在 `SDK/Basic.cpp`；`UObject::GObjects`、`FName::ToString()`、`UWorld::GetWorld()`、生成类里的 `ProcessEvent` 内部都会走 `DFRuntime`，所以只要编译了 `Basic.cpp` 即可离线使用。
- `Off::InSDK::*` 里是本次导出探到的 RVA/索引，作为运行时的兜底值；运行时探测成功会优先使用探测结果。
- 不需要导入任何 dumper 的 `.lib`，也不需要 `netbios.dll`/`DFDumperRun.dll` 留在目标进程里。
- 仅用于 Windows x64 MSVC（C++20）。

### 4. 本次导出实测定位结果（v1.2）
- EXE 基址：`0x140000000`（`DFRuntime::GetGameImageBase()`）
- GNames FNamePool：RVA `0x1ECE8700`（绝对地址 `0x15ECE8700`）
- GWorld 全局槽：RVA `0x1E122428`（指向当前 `UWorld` 实例）
- ProcessEvent：vtable Index `68`（`0x44`），函数 RVA `0x118BF970`（绝对地址 `0x1518BF970`）
- 合成对象表：约 24.7 万个对象（随对局内存加载浮动），`UObject::GObjects` 直接指向合成表
- 关键布局：`UClass::CastFlags = 0xE0`、`UFunction::FunctionFlags = 0xC0`、`UEnum::Names = 0x40`、`FProperty::ElementSize = 0x40`
- 注入方式：ReverseSword 的 `rip` 方式可成功注入；`hidden`/`apc`/`vmcall`/`hijack` 在受保护进程上会被拦截（不是 DLL 的问题）

## 更新日志

### v1.2（2027-01-02）
- **GWorld 探测已修复并落地**：放宽对象表 `EClassCastFlags` 过滤（不再丢弃带 Actor 标志的类），并补充扫描非私有可读内存收集 `UWorld` 实例；在所有可写节里按引用计数选出真正的 GWorld 全局槽，本轮命中 RVA `0x1E122428`。
- **ProcessEvent 探测已修复并落地**：先用 `FOV` / `ToggleSpeaking` / `WasInputKeyJustPressed` 三个 UFunction 锚点实测确认 `UFunction::FunctionFlags = 0xC0`，再按 Native 函数的 `[this+0xC0] & 0x400/0x8000` 特征码计票过滤伪函数，本轮命中 vtable slot `68`、RVA `0x118BF970`。
- **真实的 GNames / GWorld / ProcessEvent 写入 `Off::InSDK`**：`ApplyOffsets()` 不再在初始化阶段清空已探测到的 `GNames`、`GWorld`、`PEIndex`、`PEOffset`，导出的 `Basic.hpp` 中这些值不再是 0。
- **属性偏移修正**（由内存转储 + 实测校验）：`FProperty::ElementSize = 0x40`、`BoolProperty::Base = 0x89`、`DelegateProperty::SignatureFunction = 0x88`、`SetProperty::ElementProp = 0x88`、`ClassProperty::MetaClass = 0x98`、`EnumProperty::Base = 0x88` 等。
- **UEnum 名称/值修复**：`UEnum::Names` 改为原生读取（不再被 SafeObjectPtr 的 vtable 校验误判），枚举名与枚举值可正常导出。
- **导出 SDK 可独立编译的生成器修复**：
  - 移除 `FName` 预定义成员中会触发 `static_assert(false)` 的占位行；
  - 无效 bitfield（`FieldMask` 非 2 的幂且非 `0xFF`）按普通 `uint8` 成员生成，避免非法位宽；
  - `SDK.hpp` 包 include 去重并跳过 `None/N0ne/Nome_*` 占位包，修复 `SDK/None_structs.hpp` 缺失类报错；
  - `FRotator` 预定义成员统一小写 `pitch`，修复与生成字段名冲突；
  - `FBox2D` 预定义函数改用实际前缀名（如 `CoreUObject::FVector2D`）；
  - 枚举值重名自动加后缀，成员名重名同样去重；
  - Delta Force 上跳过代价过高的依赖分析，避免生成阶段卡死/闪退。
- **离线运行时（DFRuntime）保留并继续作为默认**：生成的 `SDK/Basic.hpp` + `SDK/Basic.cpp` 自定位 EXE 基址、FNamePool、GWorld、ProcessEvent 并合成对象表，`GObjects` 指向合成表，`GetImageBaseBody()` 返回游戏 EXE 基址；脱离 dumper DLL 即可编译进自己的项目。
- **说明**：导出时对象表扫描与生成耗时约 2 分钟，期间请勿操作游戏；若长时间卡在生成阶段，优先确认游戏是否已闪退（日志见 `DFDLLDumper.log`）。

### v1.1 / v1.0（2027-01-02）
- 把生成的 SDK 改成运行时自定位 GNames/GWorld/ProcessEvent，并合成 GObjects 表。
- FNamePool（GNames）真实定位：优先校验已知槽（RVA `0x1ECE8700`），失败后在窗口及 EXE 可写节扫描校验条目，并按实际 FNameEntry 布局解码。
- 对象表改为扫描进程私有可写内存按 UObject 特征重建（`BuildObjectTable()`），不再硬编码 GUObjectArray 地址；`UObject::GObjects` 指向合成表。
- `GetImageBaseBody()` 改为返回游戏 EXE 基址。
- 控制台输出、文件头注释链接更新；GWorld / ProcessEvent 在 v1.1 中暂未命中（v1.2 已修复）。

# 以下是雅文鉴赏
<div align="center">
  <img src=".\deobf.jpg" width="300">
  <img src=".\deobf2.png" width="300">
  <img src=".\deobf3.png" width="300">
</div>
 
## 世界最好防破解👍👍👍

## 咸鱼圈大米
<div align="center">
  <img src=".\xianyu.jpg" width="300">  
  <br>值得注意的是笔者与此人居然有共同群聊
</div>
<div align="center">
  <img src=".\quandami.jpg" width="300">  
  <br>圈大米
  <br>这个不是上面那个人
</div>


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
