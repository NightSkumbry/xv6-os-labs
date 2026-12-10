# Операционные системы — Лабораторные работы (Xv6 RISC-V)

| Студент | Группа | ИСУ |
| :--- | :---: | :---: |
| Осипов В. В. | P3319 | 466972 |

## Лабораторные работы

| № | Лабораторная работа | Уровень | Отчёт | Дата сдачи | Оценка |
| :-: | :--- | :-: | :--- | :-: | :-: |
| 1 | [Shebang](doc/lab/shebang.md) | M\* | [PDF](report/shebang/main.pdf) · [Typst](report/shebang/typst) | 17.11.2026 | A |
| 2 | [Hugepages](doc/lab/hugepage.md) | L | [PDF](report/hugepage/main.pdf) · [Typst](report/hugepage/typst) | 01.12.2026 | A |
| 3 | [Swap](doc/lab/swap.md) | L | [PDF](report/swap/main.pdf) · [Typst](report/swap/typst) | — | — |

\* *Уровень `M` актуален на момент сдачи (`17.11.2026`), позднее сложность задания была снижена до `S`.*

## Сборка и запуск

```bash
make clean && make qemu
```

Доступные команды и тесты внутри QEMU:
- `runtests` — `#!/sh`-сценарий последовательного запуска `shebangtest` (11 тестов), `hugepagetest` (9 тестов) и `swaptest` (9 тестов);
- `shebangdepth <1..16>` — утилита изменения максимальной глубины вложенности `#!`;
- `usertests` — полный регрессионный прогон Xv6.

## Добавленные системные вызовы

| Номер | Системный вызов | Лабораторная | Назначение |
| :-: | :--- | :--- | :--- |
| `23` | `set_shebang_depth(int new_depth)` | 1 (Shebang) | Задаёт лимит вложенности `#!` в диапазоне `1..16` |
| `24` | `pgpte(void *va, int level)` | 2 (Hugepages) | Возвращает `pte_t` таблицы Sv39 для `va` на уровне `0..2` |
| `25` | `swap_balloon(int keep_ram_pages, int reserve_swap_slots)` | 3 (Swapping) | Занимает свободную 4 КБ RAM сверх `keep_ram_pages` и резервирует `reserve_swap_slots` слотов подкачки для тестов |
| `26` | `swap_stats(int what)` | 3 (Swapping) | Возвращает число свободных кадров 4 КБ RAM (`0`) или свободных слотов подкачки (`1`) |
