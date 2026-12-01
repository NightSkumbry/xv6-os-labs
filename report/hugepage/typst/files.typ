#let files(
  doc
) = {
  [
= Изменённые и добавленные файлы

Ниже приведён полный перечень файлов ядра, пользовательского пространства и тестовой инфраструктуры, созданных или модифицированных при выполнении лабораторной работы (ссылки ведут на файлы в ветке `main` репозитория проекта).

#figure(
  table(
    columns: (1.2fr, 0.7fr, 2fr),
    inset: 5pt,
    align: (left, center, left),
    table.header([*Файл*], [*Статус*], [*Назначение изменений*]),
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/main/kernel/memlayout.h")[`kernel/memlayout.h`]], [Изменён], [Определена константа `SUPERPAGESAMOUNT = 8` (размер пула 16 МБ).],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/main/kernel/riscv.h")[`kernel/riscv.h`]], [Изменён], [Добавлен программный флаг `PTE_SUPER (1L << 8)` (бит `8` поля `RSW`) и макросы `SUPERPGSIZE`, `SUPERPGROUNDUP`, `SUPERPGROUNDDOWN`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/main/kernel/defs.h")[`kernel/defs.h`]], [Изменён], [Объявлены `superalloc()`, `superfree()` и обновлённая сигнатура `int uvmunmap(...)`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/main/kernel/kalloc.c")[`kernel/kalloc.c`]], [Изменён], [Граница `PGSTOP`, отдельный список `superfreelist`, инициализация `freesuperrange()`, аллокатор `superalloc()` и освобождение `superfree()`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/main/kernel/vm.c")[`kernel/vm.c`]], [Изменён], [Единый `walk_internal()`, строгий `walk_levels()`, `walk()` с остановкой на `PTE_SUPER`, `mapsuperpage()`, `uvmalloc()`, `uvmunmap()` с *demotion*, `uvmdealloc()`, `uvmcopy()`, `walkaddr()`, `copyout()`, `ismapped()` и `sys_pgpte()`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/main/kernel/proc.c")[`kernel/proc.c`]], [Изменён], [Обработка возврата `(uint64)-1` от `uvmdealloc()` в функции `growproc()`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/main/kernel/syscall.h")[`kernel/syscall.h`]], [Изменён], [Назначен номер диагностического системного вызова `SYS_pgpte = 24`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/main/kernel/syscall.c")[`kernel/syscall.c`]], [Изменён], [Объявлена внешняя `sys_pgpte` и добавлена в диспетчерскую таблицу `syscalls[]`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/main/user/user.h")[`user/user.h`]], [Изменён], [Объявлен пользовательский прототип `uint64 pgpte(void *va, int level)`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/main/user/usys.pl")[`user/usys.pl`]], [Изменён], [Добавлена генерация ассемблерной заглушки `entry("pgpte")`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/main/user/hugepagetest.c")[`user/hugepagetest.c`]], [Добавлен], [Набор из 9 изолированных тестов для проверки суперстраниц, ловушки пустой L0, *demotion*, `fork`, фолбэка, `sbrklazy` и `#!`-скриптов.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/main/runtests")[`runtests`]], [Добавлен], [Комплексный `#!/sh`-сценарий последовательного запуска `shebangtest` и `hugepagetest`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/main/Makefile")[`Makefile`]], [Изменён], [Добавлена цель `$U/_hugepagetest` и включён сценарий `runtests` в образ файловой системы `fs.img`.]
  ),
  caption: [Сводка изменённых и добавленных файлов проекта (Hugepages)]
) <tab-hp-files>

#doc
]
}
