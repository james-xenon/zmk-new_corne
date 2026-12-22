# Corne V39.2 — повторный аудит питания

База: V39.1 Combo Fix. Накладывать поверх V39.1, прошивать обе половины
обычными UF2 без settings_reset. Studio 0.7.0 совместима.
В архив включены также файлы V39.1; комбо не меняются.

## Найдено и исправлено
Штатный Sharp ls0xx в Zephyr v3.5.0+zmk-fixes завершает синхронный
display_write вызовом spi_release_dt, но spi_nrfx_spim сохраняет
инициализированный SPIM. В прямом рендерере Corne V23–V39.1 не было
явного suspend выделенного SPI0 после кадра. Nordic рекомендует
останавливать/отключать SPIM, когда он не нужен.

- Включение SPI0 только перед реальной записью изменённых строк.
- Suspend после всей синхронной транзакции, включая ошибку.
- Неизменённый кадр не включает SPI. При ошибке suspend следующий
  штатный экранный event повторяет только suspend.
- Один mutex на экранную передачу и её PM. Перед общим system PM
  существующий sleep worker ждёт окончания передачи до 250 мс.
  При ошибке используется существующий путь отмены/повтора сна.
  Уже установленный sleep_transition запрещает новые передачи.
- Отложенный при попытке сна кадр/инициализация восстанавливаются
  при штатном возврате ACTIVE/IDLE. Нет новых периодических задач.
- Питание самого LCD, VCOM, изображение, частота SPI и рендеринг
  не изменены. Штатный драйвер Sharp не переписан.
- V38 power audit: в странице 2, поле flags, bit4 (16) означает
  наличие новых данных, bit5 (32) — NRF_SPIM0->ENABLE != 0.
  Studio 0.7.0 сохраняет flags в исходном JSON. Формат 4 int32,
  номера RPC и страницы split сохранены. Обычно bit5 = 0 вне кадра.

## Остальные проверенные участки
- P0.13 LED rail: boot/PM resume OFF, SPIM3 suspend при отсутствии
  видимого спроса. Erratum 195 и 246 уже имеют исправления.
- SAADC: один канал VDDH, 16x oversampling, STOP/STOPPED/disable,
  период 60 с только ACTIVE; в IDLE/SLEEP таймер остановлен.
  Errata 241/276 требуют нескольких каналов; не добавляем
  неподтверждённый сброс ADC. Erratum 277 зависит от GPIO SENSE
  и конкретной ревизии; не меняем схему пробуждения наугад.
- DC/DC и внешний LFCLK: включены в сохранённых конфигурациях
  обеих ролей (fixtures/v23_direct). Фактическая плата и текущая
  ARM .config требуют отдельной проверки.
- Матрица: interrupt-driven, QDEC справа отключён.
- Idle 60 с, deep sleep 60 мин — исходные defaults; NVS может
  содержать другие значения. Опрос активности раз в секунду
  сохранён, чтобы не менять проверенный путь сна.
- Split: штатный preferred interval 7.5 мс и latency 10 на Central;
  фактические параметры и сохранённые override могут отличаться.
  Не меняем BLE, мощность TX, тайминги, раскладку, Hold-Tap, Tap Dance,
  комбо, RGB, формулу SOC или настройки.
- Studio 0.7.0 автоматически читает активную вкладку примерно каждые
  10 с (или чаще при догрузке). Для автономного теста закрыть Studio.

## Проверка
Сравнить два экспорта «Память и ресурсы → Аудит разряда батареи»
после штатного замера на батарее, с интервалом 24 ч, в одном boot.
LED rail on-time не должен расти без видимой индикации; SPIM3 и
SPIM0 обычно выключены вне передачи; SAADC обычно выключен вне
замера. Сравнить мВ, фактическую split latency и uptime.
Счётчики сбрасываются при System OFF/перезагрузке; такие интервалы
нельзя вычитать напрямую. GPIO/ENABLE не являются измерением тока.
Если правая продолжит разряжаться быстрее при выключенном rail,
проверить ток в ACTIVE, IDLE и после System OFF, ёмкость батареи,
зарядник, утечки платы и фактическое напряжение питания LED.
Ток и целевая ARM-сборка здесь не измерены; экономия не гарантирована.

## Источники
- https://raw.githubusercontent.com/zmkfirmware/zmk/v0.3.0/app/west.yml
- https://raw.githubusercontent.com/zmkfirmware/zephyr/v3.5.0%2Bzmk-fixes/drivers/spi/spi_nrfx_spim.c
- https://raw.githubusercontent.com/zmkfirmware/zephyr/v3.5.0%2Bzmk-fixes/drivers/display/ls0xx.c
- https://raw.githubusercontent.com/zmkfirmware/zmk/v0.3.0/app/boards/shields/nice_view/nice_view.overlay
- https://docs.nordicsemi.com/r/bundle/ps_nrf52840/page/spim.html
- https://zmk.dev/docs/features/low-power-states
- https://zmk.dev/docs/features/split-keyboards
