#let files(
  doc
) = {
  [
= Изменённые и добавленные файлы

Ниже приведён полный перечень файлов ядра, пользовательского пространства, документации и сборки, добавленных, изменённых или удалённых в ветке `lab-procfs` относительно ветки `main`.

#figure(
  table(
    columns: (1.2fr, 0.7fr, 2fr),
    inset: 3.8pt,
    align: (left, center, left),
    table.header([*Файл*], [*Статус*], [*Назначение изменений*]),
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-procfs/kernel/procfs.h")[`kernel/procfs.h`]], [Добавлен], [Константа `PROCFS_PID_SLOT_STRIDE`, `enum proc_node_type`, структуры `smap_region`, `smap_summary`, `proc_status_info`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-procfs/kernel/procfs.c")[`kernel/procfs.c`]], [Добавлен], [Роутинг путей (`./proc`, `/proc`, `/proc/self`), `node_inum()`, `parse_uint()`, `pstream` + `ps_printf()`, генераторы всех узлов, `procfs_open`/`stat`/`read`/`write`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-procfs/kernel/param.h")[`kernel/param.h`]], [Изменён], [Определены виртуальное устройство `PROCDEV = 2` и база `PROC_INO_BASE = 0x8000`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-procfs/kernel/fs.c")[`kernel/fs.c`]], [Изменён], [Проверка `sb.ninodes >= PROC_INO_BASE` в `fsinit()`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-procfs/kernel/file.h")[`kernel/file.h`]], [Изменён], [Тип дескриптора `FD_PROC` и поля `proc_node`, `proc_pid` в `struct file`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-procfs/kernel/file.c")[`kernel/file.c`]], [Изменён], [Диспетчеризация `FD_PROC` в `filestat()`/`fileread()`/`filewrite()` и инъекция записи `"proc"` при чтении `ROOTINO`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-procfs/kernel/sysfile.c")[`kernel/sysfile.c`]], [Изменён], [Перехват `sys_open()` для `/proc` и запрет `link`, `unlink`, `mkdir`, `mknod`, `chdir`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-procfs/kernel/defs.h")[`kernel/defs.h`]], [Изменён], [Прототипы `procfs_*`, `proc_get_status()`, `proc_collect_smaps()`, `free_super_pages()`, `swap_get_stats()`, `get_shebang_depth()`/`set_shebang_depth()`, `huge_enable`, `swap_enable`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-procfs/kernel/kalloc.c")[`kernel/kalloc.c`]], [Изменён], [Счётчик `free_super_pages`, функция `free_super_pages()` и флаг `swap_enable` в `kalloc()`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-procfs/kernel/vm.c")[`kernel/vm.c`]], [Изменён], [Флаг `huge_enable` и его проверка в `uvmalloc()` и `uvmcopy()`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-procfs/kernel/swap.h")[`kernel/swap.h`]], [Изменён], [Структура `struct swap_stats` для `/proc/swapinfo`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-procfs/kernel/swap.c")[`kernel/swap.c`]], [Изменён], [Счётчики `swap_out_total`, `swap_in_total`, `clock_passes` и функция `swap_get_stats()`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-procfs/kernel/exec.c")[`kernel/exec.c`]], [Изменён], [Функции `get_shebang_depth()` и `set_shebang_depth()` вместо сискола `shbng_set_max_depth()`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-procfs/kernel/proc.c")[`kernel/proc.c`]], [Изменён], [Реализация `proc_get_status()` (`wait_lock -> p->lock`) и `proc_collect_smaps()`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-procfs/kernel/syscall.h")[`kernel/syscall.h`]], [Изменён], [Удалён номер `SYS_set_shebang_depth`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-procfs/kernel/syscall.c")[`kernel/syscall.c`]], [Изменён], [Удалена регистрация `shbng_set_max_depth`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-procfs/user/user.h")[`user/user.h`]], [Изменён], [Удалён прототип `set_shebang_depth()`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-procfs/user/usys.pl")[`user/usys.pl`]], [Изменён], [Удалён стаб `set_shebang_depth`.],
    [`user/shebangdepth.c`], [Удалён], [Утилита удалена после переноса настройки в `/proc/shebang_depth`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-procfs/user/proctest.c")[`user/proctest.c`]], [Добавлен], [Набор из 7 тестов `/proc`, потокового чтения `smaps` и контроля утечек.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-procfs/runtests")[`runtests`]], [Изменён], [Добавлен запуск `proctest` четвёртым пунктом.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-procfs/Makefile")[`Makefile`]], [Изменён], [Подключение `kernel/procfs.o`, сборка `$U/_proctest`, удаление `$U/_shebangdepth`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-procfs/doc/lab/procfs.md")[`doc/lab/procfs.md`]], [Добавлен], [Формулировка дополнительного задания `Proc FS (/proc)`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-procfs/README.md")[`README.md`]], [Изменён], [Обновлена таблица работ, убран `set_shebang_depth`, добавлены ссылки на задание, отчёт и коммиты.]
  ),
  caption: [Сводка изменённых и добавленных файлов проекта (ProcFS)]
) <tab-procfs-files>

#doc
]
}
