# Controlador Térmico com Pastilha Peltier (Arduino + PlatformIO)

Firmware em C++ para controle de aquecimento em malha fechada utilizando Arduino Uno, sensor digital DS18B20, módulo relé para acionamento de pastilha Peltier 12V, display LCD 16x2 I2C e três botões físicos para ajuste de temperatura.

O projeto foi estruturado com PlatformIO, partindo de uma base simples de leitura de termistor e evoluindo para um controle não-bloqueante com tratamento de ruídos elétricos e falha de sensor.

## Objetivo:

Controlar a temperatura de aquecimento de forma estável e segura em bancada, resolvendo limitações comuns em montagens básicas com Arduino:

- Substituição de `delay()` bloqueante por temporização com `millis()` e leitura assíncrona do sensor, mantendo a resposta imediata dos botões.
- Substituição do potenciômetro analógico por três botões (`-`, `+` e `Confirmar`), permitindo ajustar o novo valor sem alterar o estado do relé antes da confirmação.
- Controle em ponto flutuante (`float`) com histerese de `0.5 °C` para evitar acionamentos repetitivos do relé próximo à temperatura alvo.
- Tratamento de ruídos de chaveamento da pastilha Peltier (picos falsos de `85.0 °C` e `-127.0 °C` no DS18B20) e desligamento automático do relé caso o sensor se desconecte.

## Arquitetura e Funcionamento:

O `loop()` executa três rotinas independentes de forma não-bloqueante:

1. **Leitura dos botões (`processarBotoes`):** utiliza `INPUT_PULLUP` interno e filtro de debounce de `50 ms`. Os botões `-` e `+` alteram apenas a variável temporária `temperaturaEmAjuste` (entre `0 °C` e `100 °C`). O novo valor só passa a valer para o relé após o clique em `Confirmar`.
2. **Aquisição do sensor (`lerSensorDS18B20`):** lê o DS18B20 a cada `500 ms` com resolução de 10 bits (`0.25 °C`) e `setWaitForConversion(false)`, disparando a próxima conversão em segundo plano.
3. **Controle do relé e interface (`atualizarControleRele` / `atualizarDisplayLCD`):**
   - Desliga o aquecedor quando `temperaturaRealC >= temperaturaConfirmada`.
   - Liga imediatamente se o usuário confirmar um alvo maior que a temperatura atual.
   - Em operação contínua, religa quando `temperaturaRealC <= temperaturaConfirmada - 0.5`.
   - Em caso de 5 leituras inválidas consecutivas, desliga o relé por segurança e exibe `Sensor Erro!D7` no display.

```mermaid
flowchart LR
    DS18B20["DS18B20 (1-Wire / D7)"] --> Filtro["Filtro de ruído e validação"]
    Botoes["Botões - / + / OK (D8-D10)"] --> Debounce["Debounce 50 ms + Estado"]
    Filtro --> Controle["Controle térmico (Histerese 0.5 °C)"]
    Debounce --> Controle
    Controle --> Rele["Relé (D2) - Pastilha Peltier 12V"]
    Controle --> LCD["LCD 16x2 (I2C / A4, A5)"]
    Debounce --> LCD
    Controle --> Serial["Monitor Serial (9600 bps)"]
```

## Ligação do Hardware (Arduino Uno):

O display LCD 16x2 utiliza adaptador I2C (`PCF8574`), reduzindo a ligação para quatro fios e liberando as portas digitais que seriam ocupadas no modo paralelo.

| Componente | Pino / Fio | Porta Arduino Uno | Observação |
| :--- | :--- | :---: | :--- |
| Sensor DS18B20 | Dados (Amarelo/Branco) | D7 | Pull-up de `4.7k` ou `10k` ohms entre D7 e 5V |
| Sensor DS18B20 | VCC (Vermelho) / GND (Preto) | 5V / GND | Alimentação direta |
| Módulo Relé | IN (Sinal) | D2 | Polaridade ajustável em `RELE_ATIVADO_EM_LOW` |
| Display LCD I2C | SDA / SCL | A4 / A5 | Endereço padrão `0x27` (A0, A1, A2 abertos) |
| Display LCD I2C | VCC / GND | 5V / GND | Contraste regulado no trimpot do módulo I2C |
| Botão Diminuir (-) | Terminal A / B | D8 / GND | Usa `INPUT_PULLUP` interno |
| Botão Aumentar (+) | Terminal A / B | D9 / GND | Usa `INPUT_PULLUP` interno |
| Botão Confirmar (OK) | Terminal A / B | D10 / GND | Usa `INPUT_PULLUP` interno |

## Problemas Encontrados na Bancada e Correções:

Durante os testes físicos, três pontos exigiram ajuste entre hardware e firmware:

1. **Sensor digital tratado como analógico:** a base inicial usava leitura de termistor NTC via `analogRead(7)`, o que deixava a leitura estática e sensível a ruído dos botões porque a porta `D7` do Arduino Uno não possui canal ADC. A leitura foi reescrita para o protocolo 1-Wire (`OneWire` + `DallasTemperature`) e o resistor de pull-up foi reposicionado entre o pino de dados e o `5V`.
2. **Zona morta de arredondamento:** comparar a temperatura arredondada (`int`) com histerese de `1 °C` impedia o acionamento em cenários como temperatura real em `24.6 °C` (exibida como `25 °C`) com alvo confirmado em `25 °C`. A lógica passou a usar o valor `float` direto do sensor com histerese de `0.5 °C` e reavaliação imediata ao confirmar.
3. **Leituras espúrias ao chavear a Peltier:** o acionamento da carga de 12V gerava transientes pontuais que faziam o DS18B20 retornar `85.0 °C` (valor de reset do sensor) ou `-127.0 °C`, desligando o relé antes da hora. Foi adicionado um filtro para descartar saltos isolados para `85.0 °C` e tolerar até 5 falhas seguidas antes de ativar o bloqueio de segurança.

## Como Compilar e Executar:

### Requisitos:
- VS Code com a extensão PlatformIO IDE (ou PlatformIO CLI).
- Arduino Uno conectado via USB.

### Comandos:
```bash
# Clonar o repositório
git clone https://github.com/SEU-USUARIO/Aquecedor_pastilha_peltier.git
cd Aquecedor_pastilha_peltier

# Compilar (as dependências são baixadas automaticamente pelo PlatformIO)
pio run

# Fazer upload para o Arduino Uno
pio run --target upload

# Abrir monitor serial para acompanhar os logs
pio device monitor -b 9600
```

Dependências configuradas no `platformio.ini`:
- `marcoschwartz/LiquidCrystal_I2C @ ^1.1.4`
- `paulstoffregen/OneWire @ ^2.3.8`
- `milesburton/DallasTemperature @ ^3.11.0`

## Estrutura do Projeto:

```text
.
├── platformio.ini   # Ambiente ATmega328P (Uno), serial 9600 e dependências
├── src/
│   └── main.cpp     # Controle térmico, leitura DS18B20, debounce e LCD I2C
├── include/
├── lib/
└── test/
```

## Próximos Passos:

- Substituir o acionamento On/Off do relé por controle PID com PWM via MOSFET para reduzir variações térmicas.
- Persistir a última temperatura confirmada na EEPROM do microcontrolador.
- Migrar o controle para ESP32 com exposição de telemetria via API REST/MQTT para monitoramento e ajuste remoto.

## Autores:

  Matheus Oliveira Pardinho
- LinkedIn: https://www.linkedin.com/in/matheus-oliveira-pardinho-10bb81226/
- GitHub: https://github.com/matheusopardinho2006

  Vitor Bueno


  Felipe Maciel


  Eduardo Elias
