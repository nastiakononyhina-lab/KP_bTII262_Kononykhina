/*
 * Курсовой проект: «Формирование и анализ архива событий инфраструктуры»
 * Вариант 29. Кэш-сервер.
 * Автор: Кононыхина А. В., группа бТИИ-262, ВГТУ
 *
 * Программа читает сообщения кэш-сервера, накапливает их в буфере и по
 * регламенту записывает в архив: удаляет дубликаты, ищет запись с
 * максимальным hits и сортирует записи по времени.
 *
 * Формат сообщения: час:минута node hits misses (например, 10:05 1 70 55)
 * Регламент:        через 60 минут ИЛИ при заполнении буфера на 90 %
 * Дубликат:         совпадают node, hits и misses (время не учитывается)
 */

#define _CRT_SECURE_NO_WARNINGS
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Параметры программы */
#define MAX_EVENTS      10          /* размер оперативного буфера */
#define ARCHIVE_MINUTES 60          /* интервал времени регламента, мин */
#define FILL_PERCENT    90          /* порог заполнения буфера, % */
#define LINE_LEN        100         /* максимальная длина строки сообщения */
#define INPUT_FILE      "events.txt"
#define ARCHIVE_FILE    "archive.txt"
#define END_WORD        "end"       /* строка, которая завершает ввод */

/* Границы значений полей сообщения */
#define MINUTES_IN_HOUR 60
#define LAST_HOUR       23
#define LAST_MINUTE     59
#define MIN_NODE        1
#define EVENT_FIELDS    5           /* число значений в одном сообщении */
#define PERCENT_100     100

/* Коды результатов и причины архивации */
#define NOT_FOUND       (-1)        /* запись не найдена */
#define FILE_ERROR      (-1)        /* ошибка работы с файлом */
#define FIRST_PERIOD    1           /* номер первого архивного периода */
#define REASON_NONE     0           /* архивировать рано */
#define REASON_END      0           /* сообщения закончились */
#define REASON_TIME     1           /* сработало условие по времени */
#define REASON_FILL     2           /* сработало условие по заполнению */
#define REASON_BOTH     (REASON_TIME | REASON_FILL)

/* Пункты меню */
#define MENU_NONE       0           /* пункт не выбран */
#define MENU_FILE       1
#define MENU_KEYBOARD   2
#define MENU_ARCHIVE    3
#define MENU_EXIT       4

/* Логический тип */
typedef enum { FALSE, TRUE } bool_t;

/* Одно событие кэш-сервера */
typedef struct {
    int h;          /* час, 0..23 */
    int m;          /* минута, 0..59 */
    int node;       /* номер узла */
    int hits;       /* число попаданий в кэш */
    int misses;     /* число промахов кэша */
} Event;

/* Счётчики для итогового отчёта */
typedef struct {
    int received;   /* получено сообщений */
    int invalid;    /* из них некорректных */
    int before;     /* записей до фильтрации */
    int duplicates; /* отброшено дубликатов */
    int written;    /* записано в архив */
    int periods;    /* сформировано архивных периодов */
} Stats;

/* ===== Объявления функций (прототипы) ===== */

/* Время события в минутах от начала суток */
int to_minutes(const Event *pevent);

/* Разбор строки сообщения в запись (TRUE - верно, FALSE - ошибка формата) */
bool_t read_event(const char *pline, Event *pevent);

/* ===== Главная функция ===== */

/*
 * Проверочная главная функция этапа (в конце проекта будет заменена на меню).
 */
int main(void) {
    Event event;            /* прочитанная запись */
    int i;                  /* номер тестовой строки */
    const char *tests[3] = { "10:05 1 70 55", "25:10 1 2 3", "abc" };

#ifdef _WIN32
    system("chcp 65001 > nul");     /* русский текст в консоли Windows (UTF-8) */
#endif

    for (i = 0; i < 3; i++) {
        if (read_event(tests[i], &event)) {
            printf("Верно: ");
            printf("%02d:%02d узел %d, hits %d, misses %d\n", event.h, event.m, event.node, event.hits, event.misses);
        } else {
            printf("Ошибка формата: %s\n", tests[i]);
        }
    }
    return 0;
}

/* ===== Определения функций ===== */

/*
 * Переводит время события в минуты от начала суток.
 * pevent - указатель на событие.
 * Алгоритм: час умножается на 60 и прибавляется минута.
 * Возвращает число минут.
 */
int to_minutes(const Event *pevent) {
    return pevent->h * MINUTES_IN_HOUR + pevent->m;
}

/*
 * Разбирает строку сообщения и проверяет значения полей.
 * pline - строка вида «час:минута node hits misses»,
 * pevent - указатель на запись, которую нужно заполнить.
 * Алгоритм: sscanf выделяет пять чисел и лишний символ (он выявляет мусор
 * в конце строки); затем проверяются число значений и диапазоны полей.
 * Возвращает TRUE, если сообщение верно, иначе FALSE (запись не меняется).
 */
bool_t read_event(const char *pline, Event *pevent) {
    int h, m;               /* час и минута */
    int node;               /* номер узла */
    int hits, misses;       /* попадания и промахи */
    int n;                  /* число прочитанных значений */
    char extra;             /* лишний символ в конце строки */

    n = sscanf(pline, "%d:%d %d %d %d %c", &h, &m, &node, &hits, &misses, &extra);
    if (n != EVENT_FIELDS) {
        return FALSE;
    }
    if (h < 0 || h > LAST_HOUR || m < 0 || m > LAST_MINUTE) {
        return FALSE;
    }
    if (node < MIN_NODE || hits < 0 || misses < 0) {
        return FALSE;
    }

    pevent->h = h;
    pevent->m = m;
    pevent->node = node;
    pevent->hits = hits;
    pevent->misses = misses;
    return TRUE;
}