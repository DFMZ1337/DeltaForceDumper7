 # 三角洲魔改Dumper7
作者DFMZ1337 TG@MWPDT
点个star！
如果你在咸鱼看到了此项目那你就被圈了！

QQ交流群1064321413
1136817461

南梁群聊。1125207495
<div align="center">
  <img src=".\thisgay.png" width="300">
  <br>这是gay<br>
</div>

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
注入后等一会出现`[phase] idle`就是完成了
<div align="center">
  <img src=".\cmdprint.png" width="700">
</div>


## 怎么在你的项目使用此dumper导出的sdk？
注入成功后，导出结果在游戏 `Win64` 目录`Delta Force\Delta Force\DeltaForce\Binaries\Win64\DeltaForceSDK`

1. 把整个 `DeltaForceSDK` 文件夹拷贝到你的项目里
3. 把 `DeltaForceSDK` 目录加入 **包含目录**（这样 `#include "SDK.hpp"` 能解析 `SDK/...`）。
4. 把 `SDK/Basic.cpp` 加入项目一起编译（`DFRuntime` 的实现在里面；不需要链接 dumper 的 DLL/头文件/任何导出库）。

### 示例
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


## 更新日志
2027年1月2日17点更新
v1.2
GWorld修复
ProcessEvent修复
真实的 GNames / GWorld / ProcessEvent写入SDK
函数属性偏移修正
UEnum 名称/值修复
导出 SDK 可独立编译的生成器修复
离线运行时（DFRuntime）保留并继续作为默认：生成的 SDK/Basic.hpp + SDK/Basic.cpp 自定位 EXE 基址、FNamePool、GWorld、ProcessEvent 并合成对象表，GObjects 指向合成表，GetImageBaseBody() 返回游戏 EXE 基址；脱离 dumper DLL 即可编译进自己的项目。


2027年1月2日
v1.1
把生成出来的 SDK 改成运行时自定位 GNames/GWorld/ProcessEvent，并合成 GObjects 表
FNamePool（GNames）真实定位
对象表改为扫描进程私有可写内存按 UObject 特征重建
GetImageBaseBody() 改为返回游戏 EXE 基址。


# 以下是雅文鉴赏
<div align="center">
  <img src=".\deobf.jpg" width="200">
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
