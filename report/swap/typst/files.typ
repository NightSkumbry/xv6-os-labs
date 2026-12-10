#let files(
  doc
) = {
  [
= Изменённые и добавленные файлы

Ниже приведён полный перечень файлов ядра, пользовательского пространства, сборки и тестовой инфраструктуры, созданных или модифицированных в ветке `lab-swap` относительно ветки `main`.

#figure(
  table(
    columns: (1.2fr, 0.7fr, 2fr),
    inset: 3.8pt,
    align: (left, center, left),
    table.header([*Файл*], [*Статус*], [*Назначение изменений*]),
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-swap/kernel/swap.h")[`kernel/swap.h`]], [Добавлен], [Структура `phys_page_info`, флаги `SWAPPABLE` / `PINNED`, константы `PHYSPAGES`, `BITMAP_CHUNKS`, макросы `PA2IDX` / `IDX2PA`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-swap/kernel/swap.c")[`kernel/swap.c`]], [Добавлен], [`coremap` и `slotmap`, `swapinit()`, `slot_alloc()`/`slot_free()`, `swap_register_addr()`/`swap_unregister_addr()`, `swap_pin_pte()`/`swap_unpin_pa()`, 3-проходный `swap_out()`, `swap_in()` и `free_swap_pages()`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-swap/kernel/memlayout.h")[`kernel/memlayout.h`]], [Изменён], [Определены адрес контроллера `VIRTIO1 = 0x10002000L` и номер прерывания `VIRTIO1_IRQ = 2`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-swap/kernel/param.h")[`kernel/param.h`]], [Изменён], [Добавлена константа `SWAP_SLOTS = 8192` (32 МБ подкачки по 4 КБ).],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-swap/kernel/riscv.h")[`kernel/riscv.h`]], [Изменён], [Добавлены биты `PTE_A (1L << 6)` и `PTE_SWAP (1L << 9)`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-swap/kernel/defs.h")[`kernel/defs.h`]], [Изменён], [Прототипы `swap.c`, `free_ram_pages()`, `walkaddr_pin()`, обновлённые сигнатуры `vmfault()`, `virtio_disk_init()`/`intr()` и `virtio_disk_rw_page()`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-swap/kernel/main.c")[`kernel/main.c`]], [Изменён], [Вызовы `swapinit()` после `kinit()` и `virtio_disk_init(0)` / `virtio_disk_init(1)`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-swap/kernel/plic.c")[`kernel/plic.c`]], [Изменён], [Включение приоритета и маршрутизации `VIRTIO1_IRQ` в контроллере PLIC.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-swap/kernel/virtio_disk.c")[`kernel/virtio_disk.c`]], [Изменён], [Массив `disk[2]`, общий `virtio_disk_submit()` и страничный ввод-вывод `virtio_disk_rw_page()` для `swap.img`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-swap/kernel/kalloc.c")[`kernel/kalloc.c`]], [Изменён], [Счётчик `free_ram_pages`, функция `free_ram_pages()` и вызов `swap_out()` в `kalloc()` при пустом `kmem.freelist`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-swap/kernel/vm.c")[`kernel/vm.c`]], [Изменён], [`walkaddr_pin()`, поддержка `PTE_SWAP` и пинирования в `uvmunmap()`, `uvmalloc()`, `uvmcopy()`, `copyout()`, `copyin()`, `copyinstr()`, `vmfault()` и `mapsuperpage()`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-swap/kernel/trap.c")[`kernel/trap.c`]], [Изменён], [Обработка `scause == 12`, подкачка `PTE_SWAP` с проверкой прав в `usertrap()` и обработка `VIRTIO1_IRQ` в `devintr()`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-swap/kernel/exec.c")[`kernel/exec.c`]], [Изменён], [Использование `walkaddr_pin(..., 0)` и `swap_unpin_pa()` в `loadseg()`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-swap/kernel/proc.c")[`kernel/proc.c`]], [Изменён], [`freeproc_detach()` / `freeproc_resources()`, снятие спинлоков вокруг `kalloc()`, `uvmcopy()`, `copyout()` и `proc_freepagetable()` в `allocproc()`, `userinit()`, `kfork()` и `kwait()`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-swap/kernel/pipe.c")[`kernel/pipe.c`]], [Изменён], [Пакетное копирование через буфер `buf[64]` с отпусканием `pi->lock` на время `copyin()`/`copyout()` и хелпер `pipe_wait_writable()`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-swap/kernel/console.c")[`kernel/console.c`]], [Изменён], [Отпускание `cons.lock` на время `either_copyout()` в `consoleread()`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-swap/kernel/syscall.h")[`kernel/syscall.h`]], [Изменён], [Номера отладочных сисколов `SYS_swap_balloon = 25` и `SYS_swap_stats = 26`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-swap/kernel/syscall.c")[`kernel/syscall.c`]], [Изменён], [Регистрация `sys_swap_balloon` и `sys_swap_stats` в `syscalls[]`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-swap/kernel/sysproc.c")[`kernel/sysproc.c`]], [Изменён], [Реализация `sys_swap_stats()` и `sys_swap_balloon()` с откатом при ошибке.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-swap/user/user.h")[`user/user.h`]], [Изменён], [Прототипы `swap_balloon()` и `swap_stats()`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-swap/user/usys.pl")[`user/usys.pl`]], [Изменён], [Генерация стабов `swap_balloon` и `swap_stats`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-swap/user/swaptest.c")[`user/swaptest.c`]], [Добавлен], [Набор из 9 тестов подкачки, политики Clock, `PTE_X`, `fork`, `sbrklazy`, OOM и контроля утечек.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-swap/runtests")[`runtests`]], [Изменён], [Добавлен запуск `swaptest` после `shebangtest` и `hugepagetest`.],
    [#link("https://github.com/NightSkumbry/xv6-os-labs/blob/lab-swap/Makefile")[`Makefile`]], [Изменён], [Подключение `kernel/swap.o`, генерация `swap.img`, подключение диска `x1` в QEMU и сборка `$U/_swaptest`.]
  ),
  caption: [Сводка изменённых и добавленных файлов проекта (Swapping)]
) <tab-swap-files>

#doc
]
}
