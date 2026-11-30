#include <Arduino.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#include <math.h>

// ============================================================================
// MAPEAMENTO DE PINOS DO CIRCUITO (CHALEIRA COM SENSOR DS18B20 + LCD I2C)
// ============================================================================

// 1. Sensor de Temperatura Digital DS18B20 (3 fios):
//   - Fio Vermelho -> 5V
//   - Fio Preto    -> GND
//   - Fio Amarelo/Branco (Dados) -> Porta Digital 7
//   (Nota: O DS18B20 utiliza um resistor de pull-up de 4.7k ohms entre o fio de
//    Dados [Amarelo] e o 5V [Vermelho], caso não seja um módulo com resistor integrado)
const int PINO_SENSOR = 7;

// 2. Módulo Relé (Aquecedor da Chaleira):
// Conectado na porta digital 2 do Arduino.
const int PINO_RELE = 2;

// Define o nível lógico que aciona o seu relé:
// - Use HIGH se o relé for acionado por transistor NPN (BC548) ou módulo ativo em HIGH.
// - Altere para LOW caso utilize um módulo relé comercial optoacoplado ativo em nível baixo.
const int RELE_LIGADO    = HIGH;
const int RELE_DESLIGADO = LOW;

// 3. Display LCD 16x2 com Módulo Adaptador I2C (PCF8574):
//   - GND -> GND
//   - VCC -> 5V
//   - SDA -> Porta Analógica A4 (ou pino SDA dedicado)
//   - SCL -> Porta Analógica A5 (ou pino SCL dedicado)
const uint8_t ENDERECO_LCD_I2C = 0x27;
const uint8_t COLUNAS_LCD      = 16;
const uint8_t LINHAS_LCD       = 2;

// 4. Botões de Controle (Substituindo o Potenciômetro RV1 do esquema original):
// Utilizam INPUT_PULLUP interno: conecte um terminal de cada botão no pino (8, 9 ou 10)
// e o outro terminal diretamente no GND.
const int PINO_BTN_DIMINUIR  = 8;   // Botão para diminuir a temperatura (-)
const int PINO_BTN_AUMENTAR  = 9;   // Botão para aumentar a temperatura (+)
const int PINO_BTN_CONFIRMAR = 10;  // Botão para confirmar a alteração (OK)

// ============================================================================
// PARÂMETROS DE CONTROLE DE TEMPERATURA
// ============================================================================
const int TEMP_MINIMA  = 0;     // Limite mínimo de ajuste (°C)
const int TEMP_MAXIMA  = 100;   // Limite máximo de ajuste para água na chaleira (°C)
const int TEMP_INICIAL = 20;    // Temperatura alvo padrão ao ligar (°C)
const int HISTERESE    = 1;     // Histerese (°C) para evitar que o relé oscile rapidamente

// ============================================================================
// TEMPORIZAÇÃO NÃO-BLOQUEANTE (millis)
// ============================================================================
const unsigned long INTERVALO_LEITURA_MS = 500;   // Atualiza sensor e LCD a cada 500 ms
const unsigned long TEMPO_DEBOUNCE_MS    = 50;    // Filtro de ruído mecânico dos botões
const unsigned long TEMPO_MSG_CONFIRM_MS = 1200;  // Tempo de exibição do aviso de confirmação

// ============================================================================
// INSTÂNCIAS E VARIÁVEIS DE ESTADO
// ============================================================================
OneWire oneWire(PINO_SENSOR);
DallasTemperature sensorDS18B20(&oneWire);
LiquidCrystal_I2C lcd(ENDERECO_LCD_I2C, COLUNAS_LCD, LINHAS_LCD);

int temperaturaAtual       = 0;
int temperaturaConfirmada  = TEMP_INICIAL;  // Setpoint ativo usado pelo controle do relé
int temperaturaEmAjuste    = TEMP_INICIAL;  // Valor temporário alterado pelos botões +/-
bool sensorConectado       = true;          // Indica se o DS18B20 respondeu corretamente
bool ajustePendente        = false;         // Indica se há alteração aguardando confirmação
bool aquecedorLigado       = false;         // Estado atual do relé do aquecedor
bool exibindoConfirmacao   = false;         // Flag para feedback visual no LCD após confirmar

unsigned long ultimaAtualizacaoSensor = 0;
unsigned long instanteConfirmacao     = 0;

// Estrutura auxiliar para controle de debounce individual de cada botão
struct Botao {
  int pino;
  int estadoEstavel;
  int ultimaLeitura;
  unsigned long ultimoTempoDebounce;
};

Botao btnDiminuir  = {PINO_BTN_DIMINUIR,  HIGH, HIGH, 0};
Botao btnAumentar  = {PINO_BTN_AUMENTAR,  HIGH, HIGH, 0};
Botao btnConfirmar = {PINO_BTN_CONFIRMAR, HIGH, HIGH, 0};

// ============================================================================
// PROTÓTIPOS DAS FUNÇÕES
// ============================================================================
bool botaoFoiPressionado(Botao &botao);
void processarBotoes();
void lerSensorDS18B20();
void atualizarControleRele();
void atualizarDisplayLCD();
void imprimirStatusSerial();

// ============================================================================
// CONFIGURAÇÃO INICIAL (SETUP)
// ============================================================================
void setup() {
  Serial.begin(9600);

  // Configura o pino do relé e garante que o aquecedor inicie desligado
  pinMode(PINO_RELE, OUTPUT);
  digitalWrite(PINO_RELE, RELE_DESLIGADO);

  // Configura os pinos dos 3 botões com resistor de pull-up interno ativado
  pinMode(PINO_BTN_DIMINUIR,  INPUT_PULLUP);
  pinMode(PINO_BTN_AUMENTAR,  INPUT_PULLUP);
  pinMode(PINO_BTN_CONFIRMAR, INPUT_PULLUP);

  // Ativa pull-up interno auxiliar no pino do sensor e inicializa o DS18B20
  pinMode(PINO_SENSOR, INPUT_PULLUP);
  sensorDS18B20.begin();
  sensorDS18B20.setResolution(10); // Resolução de 10 bits (conversão rápida < 190ms)

  // Inicializa o Display LCD 16x2 via I2C e acende a luz de fundo (backlight)
  lcd.init();
  lcd.backlight();
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("Chaleira Intelig");
  lcd.setCursor(0, 1);
  lcd.print("Iniciando...");

  Serial.println("================================================");
  Serial.println(" Sistema de Controle - Chaleira (DS18B20 + I2C) ");
  Serial.println("================================================");

  // Faz a primeira conversão completa durante a tela de abertura
  sensorDS18B20.setWaitForConversion(true);
  sensorDS18B20.requestTemperatures();

  // Passa para modo assíncrono (não trava o loop enquanto o DS18B20 converte)
  sensorDS18B20.setWaitForConversion(false);

  delay(1000);
  lcd.clear();

  // Lê o resultado da primeira conversão e atualiza relé e LCD
  lerSensorDS18B20();
  atualizarControleRele();
  atualizarDisplayLCD();
  ultimaAtualizacaoSensor = millis();
}

// ============================================================================
// LAÇO PRINCIPAL (LOOP)
// ============================================================================
void loop() {
  // 1. Verifica continuamente os botões (sem delay bloqueante)
  processarBotoes();

  // 2. Controla o término da mensagem temporária de confirmação no LCD
  if (exibindoConfirmacao && (millis() - instanteConfirmacao >= TEMPO_MSG_CONFIRM_MS)) {
    exibindoConfirmacao = false;
    atualizarDisplayLCD();
  }

  // 3. A cada 500 ms, coleta a temperatura pronta do DS18B20, atualiza o relé e o LCD
  if (millis() - ultimaAtualizacaoSensor >= INTERVALO_LEITURA_MS) {
    ultimaAtualizacaoSensor = millis();
    lerSensorDS18B20();
    atualizarControleRele();
    atualizarDisplayLCD();
    imprimirStatusSerial();
  }
}

// ============================================================================
// IMPLEMENTAÇÃO DAS FUNÇÕES AUXILIARES
// ============================================================================

bool botaoFoiPressionado(Botao &botao) {
  int leituraAtual = digitalRead(botao.pino);
  bool eventoClique = false;

  if (leituraAtual != botao.ultimaLeitura) {
    botao.ultimoTempoDebounce = millis();
  }

  if ((millis() - botao.ultimoTempoDebounce) > TEMPO_DEBOUNCE_MS) {
    if (leituraAtual != botao.estadoEstavel) {
      botao.estadoEstavel = leituraAtual;
      if (botao.estadoEstavel == LOW) {
        eventoClique = true;
      }
    }
  }

  botao.ultimaLeitura = leituraAtual;
  return eventoClique;
}

void processarBotoes() {
  // Botão Diminuir (-)
  if (botaoFoiPressionado(btnDiminuir)) {
    if (temperaturaEmAjuste > TEMP_MINIMA) {
      temperaturaEmAjuste--;
    }
    ajustePendente = (temperaturaEmAjuste != temperaturaConfirmada);
    exibindoConfirmacao = false;

    Serial.print("[BOTAO -] Temperatura em ajuste: ");
    Serial.print(temperaturaEmAjuste);
    Serial.println(" *C (Pressione CONFIRMAR para aplicar)");

    atualizarDisplayLCD();
  }

  // Botão Aumentar (+)
  if (botaoFoiPressionado(btnAumentar)) {
    if (temperaturaEmAjuste < TEMP_MAXIMA) {
      temperaturaEmAjuste++;
    }
    ajustePendente = (temperaturaEmAjuste != temperaturaConfirmada);
    exibindoConfirmacao = false;

    Serial.print("[BOTAO +] Temperatura em ajuste: ");
    Serial.print(temperaturaEmAjuste);
    Serial.println(" *C (Pressione CONFIRMAR para aplicar)");

    atualizarDisplayLCD();
  }

  // Botão Confirmar (OK)
  if (botaoFoiPressionado(btnConfirmar)) {
    temperaturaConfirmada = temperaturaEmAjuste;
    ajustePendente = false;
    exibindoConfirmacao = true;
    instanteConfirmacao = millis();

    Serial.print("[CONFIRMAR] Nova temperatura alvo confirmada: ");
    Serial.print(temperaturaConfirmada);
    Serial.println(" *C");

    // Reavalia imediatamente o estado do relé com a nova temperatura confirmada
    atualizarControleRele();
    atualizarDisplayLCD();
  }
}

void lerSensorDS18B20() {
  float leituraC = sensorDS18B20.getTempCByIndex(0);

  // Dispara imediatamente a próxima conversão em segundo plano no DS18B20
  sensorDS18B20.requestTemperatures();

  // Verifica se o sensor respondeu corretamente (DEVICE_DISCONNECTED_C = -127.0)
  if (leituraC == DEVICE_DISCONNECTED_C || leituraC < -55.0f || leituraC > 125.0f) {
    sensorConectado = false;
  } else {
    sensorConectado = true;
    temperaturaAtual = (int)round(leituraC);
  }
}

void atualizarControleRele() {
  // Segurança: se o sensor desconectar ou falhar, desliga o aquecedor imediatamente
  if (!sensorConectado) {
    aquecedorLigado = false;
    digitalWrite(PINO_RELE, RELE_DESLIGADO);
    return;
  }

  // Lógica de Aquecimento (Chaleira) com Histerese:
  if (!aquecedorLigado && (temperaturaAtual <= (temperaturaConfirmada - HISTERESE))) {
    aquecedorLigado = true;
    digitalWrite(PINO_RELE, RELE_LIGADO);
  } else if (aquecedorLigado && (temperaturaAtual >= temperaturaConfirmada)) {
    aquecedorLigado = false;
    digitalWrite(PINO_RELE, RELE_DESLIGADO);
  }
}

void atualizarDisplayLCD() {
  char linha0[17];
  char linha1[17];
  const char simboloGrau = (char)223; // Caractere de grau (°) no controlador HD44780

  // Linha 0 (exatos 16 caracteres): Temperatura Atual ou Aviso de Erro no Sensor
  if (!sensorConectado) {
    snprintf(linha0, sizeof(linha0), "Sensor Erro!D7  ");
  } else {
    snprintf(linha0, sizeof(linha0), "Atual:%3d%cC %s",
             temperaturaAtual,
             simboloGrau,
             aquecedorLigado ? "LIG " : "DESL");
  }
  lcd.setCursor(0, 0);
  lcd.print(linha0);

  // Linha 1 (exatos 16 caracteres): Confirmação, Ajuste Pendente ou Alvo Confirmado
  if (exibindoConfirmacao) {
    snprintf(linha1, sizeof(linha1), "Salvo:%3d%cC [OK]", temperaturaConfirmada, simboloGrau);
  } else if (ajustePendente) {
    snprintf(linha1, sizeof(linha1), "Novo: %3d%cC OK? ", temperaturaEmAjuste, simboloGrau);
  } else {
    snprintf(linha1, sizeof(linha1), "Alvo: %3d%cC [OK]", temperaturaConfirmada, simboloGrau);
  }
  lcd.setCursor(0, 1);
  lcd.print(linha1);
}

void imprimirStatusSerial() {
  if (!sensorConectado) {
    Serial.println("[ERRO] Sensor DS18B20 nao detectado na Porta Digital 7! Verifique os fios e o resistor de 4.7k.");
    return;
  }

  Serial.print("Temperatura no Sensor eh: ");
  Serial.print(temperaturaAtual);
  Serial.print("*C | Alvo Confirmado: ");
  Serial.print(temperaturaConfirmada);
  Serial.print("*C");
  if (ajustePendente) {
    Serial.print(" (Em ajuste: ");
    Serial.print(temperaturaEmAjuste);
    Serial.print("*C)");
  }
  Serial.print(" | Aquecedor: ");
  Serial.println(aquecedorLigado ? "LIGADO" : "DESLIGADO");
}