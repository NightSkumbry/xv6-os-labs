#let files(
  doc
) = {
  [
= Изменённые и добавленные файлы

Ниже приведён полный перечень файлов ядра, пользовательского пространства и сборочной системы, созданных или модифицированных при выполнении лабораторной работы (ссылки ведут на файлы в ветке `main` репозитория проекта).

#figure(
  table(
    columns: (1.2fr, 0.7fr, 2fr),
    inset: 5pt,
    align: (left, center, left),
    table.header([*Файл*], [*Статус*], [*Назначение изменений*]),
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/main/kernel/exec.c")[`kernel/exec.c`]], [Изменён], [Итеративный разбор `#!` в `kexec`, страничный буфер `sbuf_page`, чередование `argv_buf[2]`, пересборка `argv` и обработчик `shbng_set_max_depth()`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/main/kernel/syscall.h")[`kernel/syscall.h`]], [Изменён], [Добавлен номер системного вызова `SYS_set_shebang_depth = 23`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/main/kernel/syscall.c")[`kernel/syscall.c`]], [Изменён], [Объявлена внешняя функция `shbng_set_max_depth` и зарегистрирована в диспетчерской таблице `syscalls[]`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/main/user/user.h")[`user/user.h`]], [Изменён], [Объявлен пользовательский прототип `int set_shebang_depth(int new_depth)`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/main/user/usys.pl")[`user/usys.pl`]], [Изменён], [Добавлена генерация ассемблерной заглушки `entry("set_shebang_depth")`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/main/user/sh.c")[`user/sh.c`]], [Изменён], [Приём файла сценария в `argv[1]`, подмена `fd 0`, отключение приглашения `$ ` (`interactive = 0`) и пропуск строк-комментариев `#`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/main/user/shebangdepth.c")[`user/shebangdepth.c`]], [Добавлен], [Утилита командной строки для изменения `MAX_DEPTH` через `set_shebang_depth()`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/main/user/shebangtest.c")[`user/shebangtest.c`]], [Добавлен], [Набор из 11 модульных тестов для проверки базового запуска, опциональных аргументов, CRLF, вложенности, циклов и граничных ошибок.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/main/Makefile")[`Makefile`]], [Изменён], [Добавлены цели `$U/_shebangtest` и `$U/_shebangdepth` в образ `fs.img`.]
  ),
  caption: [Сводка изменённых и добавленных файлов проекта (Shebang)]
) <tab-shebang-files>

#doc
]
}
