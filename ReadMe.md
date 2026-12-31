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

### 环境要求

- **Visual Studio 2026**（MSBuild 18 / MSVC `v145` 工具集；VS 2022 自带的 `v143` 编不了，需装 VS 2026 或手动把工程里的 `PlatformToolset` 改掉）
- Windows SDK `10.0`（自动解析到本机已安装的 10.0.xxxxx）
- 语言标准工程里已写死，不用改：C++23（`stdcpp23`）/ C17（`stdc17`）
- 只构建 **x64**，Win32 不用管

### 方式一：Visual Studio

1. 用 VS 2026 打开仓库根目录的 `DFDLLDumper.slnx`
2. 配置选 **Release**，平台选 **x64**
3. 生成 → 生成解决方案（`Ctrl+Shift+B`）

### 方式二：MSBuild 命令行

在仓库根目录执行：

```bat
"C:\Program Files\Microsoft Visual Studio\18\Community\MSBuild\Current\Bin\MSBuild.exe" DFDLLDumper.slnx /p:Configuration=Release /p:Platform=x64 /m
```

也可以直接编工程文件（输出路径会不一样，见下方）：

```bat
MSBuild.exe src\d7\Dumper.vcxproj /p:Configuration=Release /p:Platform=x64 /m
```

### 输出

- 走 `DFDLLDumper.slnx`：`x64\Release\Dumper-7.dll`（同目录带 `Dumper-7.pdb`）
- 直接编 `Dumper.vcxproj`：`src\d7\x64\Release\Dumper-7.dll`

### 常见问题

- 报资源编译 `fatal error RC1109` 或 `LNK1327: 运行 rc.exe 期间出错`：是 `TEMP`/`TMP` 所在盘写不了或没空间，把 `TEMP`/`TMP` 指到空闲盘再构建即可，例如：

```bat
set TEMP=F:\tmp
set TMP=F:\tmp
```

- 报找不到 `df/DFCompat.h`：确认用的是本仓库当前的 `Dumper.vcxproj`（已把 `$(ProjectDir)..` 加进包含目录）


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
