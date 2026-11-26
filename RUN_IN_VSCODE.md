# VS Code e kibhabe run korbe

## Age dorkar: g++ compiler
- Windows: MSYS2 (https://www.msys2.org) install kore MinGW g++ (`pacman -S mingw-w64-ucrt-x86_64-gcc`) install koro
  ar `C:\msys64\ucrt64\bin` PATH e add koro. (Othoba WSL/Ubuntu use koro.)
  Check: terminal e `g++ --version`
- Linux: `sudo apt install g++`   |  Mac: `xcode-select --install`

## Steps
1. VS Code: File > Open Folder > ei `MiniType` folder ta kholo.
2. `Ctrl+Shift+B` chapo (Build MiniType) -> compile hobe.
3. `Ctrl+Shift+P` > "Tasks: Run Task" > "Run MiniType (server)"
   othoba terminal e:  Windows `.\minitype.exe --serve 8080`   Linux/Mac `./minitype --serve 8080`
4. Browser e kholo: http://localhost:8080
5. Code lekho/sample file select koro; "Check Types" ba Ctrl+Enter chapo.

Server bondho korte terminal e Ctrl+C.
Folder er bhitor theke run korte hobe (web/index.html khuje paoar jonno).
