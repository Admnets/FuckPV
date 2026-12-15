# SOURCE_OFFER — предложение исходного кода

Продукт FuckPV распространяется под GNU General Public License v3.0 or later,
поскольку включает Betaflight 4.5.1 (GPL-3.0) в том же процессе.

Для каждой распространяемой сборки (бинарники Windows/Linux, WASM-бандл) Corresponding Source
включает: исходники монорепозитория на теге релиза, сабмодуль `third_party/betaflight` на теге
4.5.1 (commit `77d01ba3b76a22909d5f09cb0628820141f95eaa`, upstream
`https://github.com/betaflight/betaflight`), патч-сет `src/fc_sitl/patches/`, host-HAL и фасад
desktop-бэкенда `src/fc_sitl/bf_host/` + `src/fc_sitl/fc_betaflight.c`, скрипты сборки и флаги
Emscripten, тексты лицензий (`LICENSES/GPL-3.0-or-later.txt`, `LICENSES/MIT.txt`). Desktop-сборка
(`-DMT_FC_BACKEND=betaflight`) статически линкует Betaflight 4.5.1; web-сборка Betaflight не
содержит.

Способ предоставления исходников: публичный репозиторий
https://github.com/kotik-1337/FuckPV (тег релиза; архивы исходников — раздел Releases того же
репозитория). Для сборок, распространяемых отдельно от репозитория, в комплекте/описании
указывается ссылка на соответствующий тег и письменное предложение исходников по контакту ниже.

Контакт: GitHub Issues проекта — https://github.com/kotik-1337/FuckPV/issues
(отдельный почтовый адрес для запросов Corresponding Source на момент T-010 не опубликован).
