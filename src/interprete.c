#define _POSIX_C_SOURCE 200809L /* para isatty() */

#include "interprete.h"
#include "errores.h"
#include "formato.h"

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static TablaSimbolos *mesa;

/* Resultado de ejecutar una lista de instrucciones. */
typedef enum { EJ_ERROR = 0, EJ_OK = 1, EJ_ENTREGA = 2 } Resultado;

static Resultado ejecutar_instrucciones(Nodo *const *instrucciones, int cantidad,
                                        Valor *entregado);
static int llamar_preparacion(const Nodo *llamada, Valor *salida);

/* Limite de preparaciones abiertas a la vez (una dentro de otra). */
#define PROFUNDIDAD_MAXIMA 1000
static int profundidad;

/* Convierte un valor al tipo del molde (unica conversion: porciones -> tazas). */
static Valor convertir(Valor valor, TipoDato destino) {
  if (destino == TIPO_TAZAS && valor.tipo == TIPO_PORCIONES) {
    valor.tazas = (double)valor.porciones;
    valor.tipo = TIPO_TAZAS;
  }
  return valor;
}

static double como_decimal(const Valor *valor) {
  return valor->tipo == TIPO_TAZAS ? valor->tazas : (double)valor->porciones;
}

/* Guarda un resultado entero revisando que quepa en porciones (int). */
static int resultado_porciones(long long resultado, int linea, Valor *salida) {
  if (resultado < INT_MIN || resultado > INT_MAX) {
    reportar_error(FASE_EJECUCION, linea,
                   "se desbordó el molde: el resultado %lld no cabe en porciones.",
                   resultado);
    return 0;
  }
  salida->tipo = TIPO_PORCIONES;
  salida->porciones = (int)resultado;
  return 1;
}

static int evaluar(const Nodo *nodo, Valor *salida);

/* Devuelve el elemento bandeja[indice], o NULL si la posicion no existe. */
static Valor *elemento_de_bandeja(const Nodo *nodo, const Nodo *indice) {
  Simbolo *simbolo = tabla_simbolo(mesa, nodo->simbolo);
  if (simbolo == NULL) return NULL;
  Valor posicion;
  if (!evaluar(indice, &posicion)) return NULL;
  Valor *bandeja = &simbolo->valor;
  if (posicion.porciones < 0 || posicion.porciones >= bandeja->largo) {
    reportar_error(FASE_EJECUCION, nodo->linea,
                   "La bandeja '%s' tiene %d elemento%s: la posición %d no "
                   "existe (van de 0 a %d).",
                   simbolo->nombre, bandeja->largo,
                   bandeja->largo == 1 ? "" : "s", posicion.porciones,
                   bandeja->largo - 1);
    return NULL;
  }
  return &bandeja->elementos[posicion.porciones];
}

/* Evalua una expresion. Si el resultado es betun, quien llama lo libera. */
static int evaluar(const Nodo *nodo, Valor *salida) {
  memset(salida, 0, sizeof(*salida));

  switch (nodo->clase) {
  case NODO_LITERAL:
    salida->tipo = nodo->tipo_dato;
    switch (nodo->tipo_dato) {
    case TIPO_PORCIONES: salida->porciones = nodo->valor.porciones; break;
    case TIPO_TAZAS: salida->tazas = nodo->valor.tazas; break;
    case TIPO_BETUN: salida->betun = copiar_texto(nodo->valor.betun); break;
    case TIPO_CHISPA: salida->chispa = nodo->valor.chispa; break;
    case TIPO_PUNTO: salida->punto = nodo->valor.punto; break;
    case TIPO_NADA:
    case TIPO_DESCONOCIDO: return 0;
    }
    return 1;

  case NODO_IDENTIFICADOR: {
    Simbolo *simbolo = tabla_simbolo(mesa, nodo->simbolo);
    if (simbolo == NULL) return 0;
    valor_asignar(salida, &simbolo->valor); /* copia (betun y bandejas) */
    return 1;
  }

  case NODO_POSICION: {
    /* bandeja[posicion] */
    Valor *elemento = elemento_de_bandeja(nodo, nodo->hijos[0]);
    if (elemento == NULL) return 0;
    valor_asignar(salida, elemento);
    return 1;
  }

  case NODO_OPERACION: {
    Valor izquierda, derecha;
    if (!evaluar(nodo->hijos[0], &izquierda)) return 0;
    if (!evaluar(nodo->hijos[1], &derecha)) return 0;

    if (nodo->tipo_dato == TIPO_TAZAS) {
      double a = como_decimal(&izquierda), b = como_decimal(&derecha);
      salida->tipo = TIPO_TAZAS;
      switch (nodo->operador) {
      case '+': salida->tazas = a + b; break;
      case '-': salida->tazas = a - b; break;
      case '*': salida->tazas = a * b; break;
      case '/':
        if (b == 0.0) {
          reportar_error(FASE_EJECUCION, nodo->linea,
                         "No se puede repartir entre cero: división entre 0.");
          return 0;
        }
        salida->tazas = a / b;
        break;
      }
      return 1;
    }

    long long a = izquierda.porciones, b = derecha.porciones;
    switch (nodo->operador) {
    case '+': return resultado_porciones(a + b, nodo->linea, salida);
    case '-': return resultado_porciones(a - b, nodo->linea, salida);
    case '*': return resultado_porciones(a * b, nodo->linea, salida);
    case '/':
      if (b == 0) {
        reportar_error(FASE_EJECUCION, nodo->linea,
                       "No se puede repartir entre cero: división entre 0.");
        return 0;
      }
      /* Division entera, como en C: 7 / 2 = 3 */
      return resultado_porciones(a / b, nodo->linea, salida);
    }
    return 0;
  }

  case NODO_NEGATIVO: {
    Valor interno;
    if (!evaluar(nodo->hijos[0], &interno)) return 0;
    if (interno.tipo == TIPO_TAZAS) {
      salida->tipo = TIPO_TAZAS;
      salida->tazas = -interno.tazas;
      return 1;
    }
    return resultado_porciones(-(long long)interno.porciones, nodo->linea, salida);
  }

  case NODO_FUNCION: {
    if (nodo->funcion == FUNC_CUANTOS || nodo->funcion == FUNC_SACA) {
      Simbolo *simbolo = tabla_simbolo(mesa, nodo->hijos[0]->simbolo);
      if (simbolo == NULL) return 0;
      Valor *bandeja = &simbolo->valor;
      if (nodo->funcion == FUNC_CUANTOS) {
        salida->tipo = TIPO_PORCIONES;
        salida->porciones = bandeja->largo;
        return 1;
      }
      /* saca: entrega el ultimo elemento y lo quita de la bandeja */
      if (bandeja->largo == 0) {
        reportar_error(FASE_EJECUCION, nodo->linea,
                       "No se puede sacar nada: la bandeja '%s' está vacía.",
                       simbolo->nombre);
        return 0;
      }
      bandeja->largo--;
      *salida = bandeja->elementos[bandeja->largo];
      return 1;
    }
    Valor argumento;
    if (!evaluar(nodo->hijos[0], &argumento)) return 0;
    if (nodo->funcion == FUNC_DEGUSTAR) {
      salida->tipo = TIPO_BETUN;
      salida->betun = copiar_texto(tipo_nombre(argumento.tipo));
      valor_liberar(&argumento);
      return 1;
    }
    /* rebanar: corta los decimales (2,9 -> 2) */
    if (argumento.tipo == TIPO_PORCIONES) {
      *salida = argumento;
      return 1;
    }
    if (argumento.tazas < (double)INT_MIN || argumento.tazas > (double)INT_MAX) {
      reportar_error(FASE_EJECUCION, nodo->linea,
                     "rebanar: el valor es demasiado grande para porciones.");
      return 0;
    }
    salida->tipo = TIPO_PORCIONES;
    salida->porciones = (int)argumento.tazas;
    return 1;
  }

  case NODO_LLAMADA:
    return llamar_preparacion(nodo, salida);

  case NODO_COMPARACION: {
    Valor izquierda, derecha;
    if (!evaluar(nodo->hijos[0], &izquierda)) return 0;
    if (!evaluar(nodo->hijos[1], &derecha)) {
      valor_liberar(&izquierda);
      return 0;
    }
    int resultado = 0;
    if (tipo_es_numerico(izquierda.tipo)) {
      /* porciones y tazas se comparan como decimales: 3 igual a 3,0 */
      double a = como_decimal(&izquierda), b = como_decimal(&derecha);
      switch (nodo->comparacion) {
      case COMP_MAYOR: resultado = a > b; break;
      case COMP_MENOR: resultado = a < b; break;
      case COMP_MAYOR_IGUAL: resultado = a >= b; break;
      case COMP_MENOR_IGUAL: resultado = a <= b; break;
      case COMP_IGUAL: resultado = a == b; break;
      case COMP_DISTINTO: resultado = a != b; break;
      }
    } else {
      /* igual a / distinto de entre betun, chispa o punto */
      int iguales = 0;
      switch (izquierda.tipo) {
      case TIPO_BETUN: iguales = strcmp(izquierda.betun, derecha.betun) == 0; break;
      case TIPO_CHISPA: iguales = izquierda.chispa == derecha.chispa; break;
      case TIPO_PUNTO: iguales = izquierda.punto == derecha.punto; break;
      default: break;
      }
      resultado = nodo->comparacion == COMP_DISTINTO ? !iguales : iguales;
    }
    valor_liberar(&izquierda);
    valor_liberar(&derecha);
    salida->tipo = TIPO_PUNTO;
    salida->punto = resultado;
    return 1;
  }

  case NODO_LOGICA: {
    Valor izquierda, derecha;
    if (!evaluar(nodo->hijos[0], &izquierda)) return 0;
    salida->tipo = TIPO_PUNTO;
    /* Corto circuito: si ya se sabe el resultado, no se evalua la derecha. */
    if (nodo->logica == LOGICA_O && izquierda.punto) {
      salida->punto = 1;
      return 1;
    }
    if (nodo->logica == LOGICA_Y && !izquierda.punto) {
      salida->punto = 0;
      return 1;
    }
    if (!evaluar(nodo->hijos[1], &derecha)) return 0;
    salida->punto = derecha.punto;
    return 1;
  }

  case NODO_NO: {
    Valor interno;
    if (!evaluar(nodo->hijos[0], &interno)) return 0;
    salida->tipo = TIPO_PUNTO;
    salida->punto = !interno.punto;
    return 1;
  }

  default:
    break;
  }
  return 0;
}

static int ejecutar_declaracion(const Nodo *nodo) {
  Simbolo *simbolo = tabla_simbolo(mesa, nodo->simbolo);
  if (simbolo == NULL) return 0;
  if (nodo->es_bandeja) {
    /* Bandeja nueva con los elementos de [a y b y c] */
    Valor bandeja = valor_bandeja_vacia(simbolo->tipo);
    const Nodo *lista = nodo->num_hijos > 0 ? nodo->hijos[0] : NULL;
    for (int i = 0; lista != NULL && i < lista->num_hijos; i++) {
      Valor elemento;
      if (!evaluar(lista->hijos[i], &elemento)) {
        valor_liberar(&bandeja);
        return 0;
      }
      elemento = convertir(elemento, simbolo->tipo);
      bandeja_agregar(&bandeja, &elemento);
      valor_liberar(&elemento);
    }
    valor_asignar(&simbolo->valor, &bandeja);
    valor_liberar(&bandeja);
    return 1;
  }
  if (nodo->num_hijos == 0) {
    /* Valor por defecto (se reinicia en cada llamada a una preparacion). */
    Valor defecto = valor_por_defecto(simbolo->tipo);
    valor_asignar(&simbolo->valor, &defecto);
    valor_liberar(&defecto);
    return 1;
  }
  Valor valor;
  if (!evaluar(nodo->hijos[0], &valor)) return 0;
  valor = convertir(valor, simbolo->tipo);
  valor_asignar(&simbolo->valor, &valor);
  valor_liberar(&valor);
  return 1;
}

static int ejecutar_asignacion(const Nodo *nodo) {
  Simbolo *simbolo = tabla_simbolo(mesa, nodo->simbolo);
  if (simbolo == NULL) return 0;

  if (nodo->num_hijos > 1) {
    /* vierte <valor> en bandeja[posicion]. */
    Valor valor;
    if (!evaluar(nodo->hijos[0], &valor)) return 0;
    valor = convertir(valor, simbolo->tipo);
    Valor *elemento = elemento_de_bandeja(nodo, nodo->hijos[1]);
    if (elemento != NULL) valor_asignar(elemento, &valor);
    valor_liberar(&valor);
    return elemento != NULL;
  }

  Valor valor;
  if (!evaluar(nodo->hijos[0], &valor)) return 0;
  valor = convertir(valor, simbolo->tipo);
  Valor *actual = &simbolo->valor;
  int ok = 1;

  switch (nodo->asignacion) {
  case ASIG_VIERTE:
    valor_asignar(actual, &valor);
    break;

  case ASIG_ESPOLVOREA:
    if (actual->tipo == TIPO_BETUN) {
      /* Une textos: "Feliz cumple" + ", Ana" */
      size_t largo = strlen(actual->betun) + strlen(valor.betun);
      char *unido = malloc(largo + 1);
      if (unido == NULL) {
        fprintf(stderr, "Sin memoria\n");
        exit(EXIT_FAILURE);
      }
      strcpy(unido, actual->betun);
      strcat(unido, valor.betun);
      free(actual->betun);
      actual->betun = unido;
    } else if (actual->tipo == TIPO_TAZAS) {
      actual->tazas += valor.tazas;
    } else {
      Valor suma;
      ok = resultado_porciones((long long)actual->porciones + valor.porciones,
                               nodo->linea, &suma);
      if (ok) actual->porciones = suma.porciones;
    }
    break;

  case ASIG_RASPA:
    if (actual->tipo == TIPO_TAZAS) {
      actual->tazas -= valor.tazas;
    } else {
      Valor resta;
      ok = resultado_porciones((long long)actual->porciones - valor.porciones,
                               nodo->linea, &resta);
      if (ok) actual->porciones = resta.porciones;
    }
    break;
  }
  valor_liberar(&valor);
  return ok;
}

/* agrega <valor> a bandeja. */
static int ejecutar_agrega(const Nodo *nodo) {
  Simbolo *simbolo = tabla_simbolo(mesa, nodo->simbolo);
  if (simbolo == NULL) return 0;
  Valor valor;
  if (!evaluar(nodo->hijos[0], &valor)) return 0;
  valor = convertir(valor, simbolo->tipo);
  bandeja_agregar(&simbolo->valor, &valor);
  valor_liberar(&valor);
  return 1;
}

/* ------------------------------------------------------------------ */
/* Entrada del teclado (Regla 7)                                       */
/* ------------------------------------------------------------------ */

/*
 * Convierte el texto escrito por el usuario en un valor del tipo pedido.
 * Devuelve 0 si el texto no sirve para ese tipo.
 */
static int leer_valor(const char *texto, TipoDato tipo, Valor *salida) {
  char *fin;
  memset(salida, 0, sizeof(*salida));
  salida->tipo = tipo;
  switch (tipo) {
  case TIPO_PORCIONES: {
    errno = 0;
    long numero = strtol(texto, &fin, 10);
    if (fin == texto || *fin != '\0' || errno == ERANGE || numero > INT_MAX ||
        numero < INT_MIN) {
      return 0;
    }
    salida->porciones = (int)numero;
    return 1;
  }
  case TIPO_TAZAS: {
    /* Se acepta 2,5 (como en Merengue) y tambien 2.5 */
    char copia[1024];
    snprintf(copia, sizeof(copia), "%s", texto);
    char *coma = strchr(copia, ',');
    if (coma != NULL) *coma = '.';
    salida->tazas = strtod(copia, &fin);
    return fin != copia && *fin == '\0';
  }
  case TIPO_BETUN:
    salida->betun = copiar_texto(texto);
    return 1;
  case TIPO_CHISPA:
    salida->chispa = texto[0] != '\0' ? texto[0] : ' ';
    return 1;
  case TIPO_PUNTO:
    if (strcmp(texto, "dorado") == 0) salida->punto = 1;
    else if (strcmp(texto, "crudo") == 0) salida->punto = 0;
    else return 0;
    return 1;
  default:
    return 0;
  }
}

static const char *pista_de_tipo(TipoDato tipo) {
  switch (tipo) {
  case TIPO_PORCIONES: return "un número entero, por ejemplo 7";
  case TIPO_TAZAS: return "un número, por ejemplo 2,5";
  case TIPO_PUNTO: return "dorado o crudo";
  default: return "un valor";
  }
}

/* pide nombre.   pide bandeja[posicion].   (como scanf en C) */
static int ejecutar_pide(const Nodo *nodo) {
  Simbolo *simbolo = tabla_simbolo(mesa, nodo->simbolo);
  if (simbolo == NULL) return 0;
  Valor *destino = &simbolo->valor;
  if (nodo->num_hijos > 0) {
    destino = elemento_de_bandeja(nodo, nodo->hijos[0]);
    if (destino == NULL) return 0;
  }

  char linea[1024];
  for (;;) {
    fflush(stdout);
    if (fgets(linea, sizeof(linea), stdin) == NULL) {
      reportar_error(FASE_EJECUCION, nodo->linea,
                     "se acabaron los datos de entrada: 'pide %s' no recibió "
                     "nada.",
                     nodo->nombre);
      return 0;
    }
    linea[strcspn(linea, "\r\n")] = '\0';
    /* Si los datos vienen de un archivo (< entradas.txt), se muestran para
       que la salida se lea como si alguien los hubiera escrito. */
    if (!isatty(fileno(stdin))) {
      printf("> %s\n", linea);
    }
    Valor leido;
    if (leer_valor(linea, simbolo->tipo, &leido)) {
      valor_asignar(destino, &leido);
      valor_liberar(&leido);
      return 1;
    }
    printf("  Eso no sirve: escribe %s.\n", pista_de_tipo(simbolo->tipo));
  }
}

/* sirve a y b y c.  Muestra los valores seguidos y termina la linea. */
static int ejecutar_sirve(const Nodo *nodo) {
  for (int i = 0; i < nodo->num_hijos; i++) {
    Valor valor;
    if (!evaluar(nodo->hijos[i], &valor)) return 0;
    char texto[1024];
    if (!valor.es_bandeja && valor.tipo == TIPO_BETUN) {
      printf("%s", valor.betun); /* el texto se muestra sin comillas */
    } else if (!valor.es_bandeja && valor.tipo == TIPO_CHISPA) {
      printf("%c", valor.chispa);
    } else {
      valor_a_texto(&valor, texto, sizeof(texto));
      printf("%s", texto);
    }
    valor_liberar(&valor);
  }
  printf("\n");
  return 1;
}

/* ------------------------------------------------------------------ */
/* Preparaciones (Regla 4)                                             */
/* ------------------------------------------------------------------ */

/*
 * Llama a una preparacion:
 *   1. calcula los argumentos (en el ambito de quien llama),
 *   2. los copia en los ingredientes,
 *   3. ejecuta los pasos hasta 'entrega' o 'fin',
 *   4. devuelve el valor entregado.
 */
static int llamar_preparacion(const Nodo *llamada, Valor *salida) {
  const Simbolo *preparacion = tabla_simbolo(mesa, llamada->simbolo);
  if (preparacion == NULL) return 0;
  const Nodo *definicion = preparacion->definicion;
  const Nodo *ingredientes = definicion->hijos[0];
  const Nodo *pasos = definicion->hijos[1];

  if (profundidad >= PROFUNDIDAD_MAXIMA) {
    reportar_error(FASE_EJECUCION, llamada->linea,
                   "la preparación '%s' se llamó demasiadas veces una dentro "
                   "de otra (más de %d). ¿Le falta un 'si' para detenerse?",
                   preparacion->nombre, PROFUNDIDAD_MAXIMA);
    return 0;
  }

  /* 1. Argumentos */
  int cantidad = llamada->num_hijos;
  Valor argumentos[64];
  for (int i = 0; i < cantidad && i < 64; i++) {
    if (!evaluar(llamada->hijos[i], &argumentos[i])) {
      for (int j = 0; j < i; j++) valor_liberar(&argumentos[j]);
      return 0;
    }
  }

  /* Recursion: si la preparacion ya estaba corriendo, sus moldes locales
     tienen valores de esa llamada. Se guardan para devolverlos al final. */
  int num_locales = preparacion->num_locales;
  Valor *guardados = NULL;
  if (num_locales > 0) {
    guardados = calloc((size_t)num_locales, sizeof(*guardados));
    if (guardados == NULL) {
      fprintf(stderr, "Sin memoria\n");
      exit(EXIT_FAILURE);
    }
    for (int i = 0; i < num_locales; i++) {
      Simbolo *local = tabla_simbolo(mesa, preparacion->primer_local + i);
      valor_asignar(&guardados[i], &local->valor);
    }
  }

  /* 2. Ingredientes */
  for (int i = 0; i < cantidad && i < 64; i++) {
    const Nodo *ingrediente = ingredientes->hijos[i];
    Simbolo *simbolo = tabla_simbolo(mesa, ingrediente->simbolo);
    Valor convertido = convertir(argumentos[i], ingrediente->tipo_declarado);
    valor_asignar(&simbolo->valor, &convertido);
    valor_liberar(&argumentos[i]);
  }

  /* 3. Pasos */
  Valor entregado;
  memset(&entregado, 0, sizeof(entregado));
  entregado.tipo = TIPO_NADA;
  profundidad++;
  Resultado resultado =
      ejecutar_instrucciones(pasos->hijos, pasos->num_hijos, &entregado);
  profundidad--;

  /* Devuelve los moldes locales a como estaban antes de esta llamada. */
  for (int i = 0; i < num_locales; i++) {
    Simbolo *local = tabla_simbolo(mesa, preparacion->primer_local + i);
    valor_asignar(&local->valor, &guardados[i]);
    valor_liberar(&guardados[i]);
  }
  free(guardados);

  if (resultado == EJ_ERROR) {
    valor_liberar(&entregado);
    return 0;
  }
  if (preparacion->tipo != TIPO_NADA && entregado.tipo == TIPO_NADA) {
    reportar_error(FASE_EJECUCION, llamada->linea,
                   "la preparación '%s' terminó sin entregar un valor.",
                   preparacion->nombre);
    return 0;
  }

  /* 4. Valor entregado */
  *salida = convertir(entregado, preparacion->tipo);
  return 1;
}

static int ejecutar_entrega(const Nodo *nodo, Valor *entregado) {
  if (nodo->num_hijos == 0) {
    entregado->tipo = TIPO_NADA;
    return 1;
  }
  return evaluar(nodo->hijos[0], entregado);
}

static Resultado ejecutar_instrucciones(Nodo *const *instrucciones, int cantidad,
                                        Valor *entregado) {
  for (int i = 0; i < cantidad; i++) {
    const Nodo *instruccion = instrucciones[i];
    int ok = 1;
    switch (instruccion->clase) {
    case NODO_DECLARACION: ok = ejecutar_declaracion(instruccion); break;
    case NODO_ASIGNACION: ok = ejecutar_asignacion(instruccion); break;
    case NODO_SIRVE: ok = ejecutar_sirve(instruccion); break;
    case NODO_AGREGA: ok = ejecutar_agrega(instruccion); break;
    case NODO_LLAMADA: {
      /* Llamada sola como instruccion: el valor (si hay) se descarta. */
      Valor descartado;
      ok = llamar_preparacion(instruccion, &descartado);
      if (ok) valor_liberar(&descartado);
      break;
    }
    case NODO_ENTREGA:
      if (!ejecutar_entrega(instruccion, entregado)) return EJ_ERROR;
      return EJ_ENTREGA;
    case NODO_PREPARACION:
      /* Solo es la definicion: se ejecuta cuando alguien la llama. */
      break;
    case NODO_PIDE: ok = ejecutar_pide(instruccion); break;
    case NODO_REPITE: {
      /* Regla 7: repite i desde a hasta b  (como for (i = a; i <= b; i++)) */
      Valor desde, hasta;
      if (!evaluar(instruccion->hijos[0], &desde)) return EJ_ERROR;
      if (!evaluar(instruccion->hijos[1], &hasta)) return EJ_ERROR;
      Simbolo *contador = tabla_simbolo(mesa, instruccion->simbolo);
      const Nodo *pasos = instruccion->hijos[2];
      for (long i = desde.porciones; i <= hasta.porciones; i++) {
        contador->valor.porciones = (int)i;
        Resultado r = ejecutar_instrucciones(pasos->hijos, pasos->num_hijos,
                                             entregado);
        if (r != EJ_OK) return r;
      }
      break;
    }
    case NODO_MIENTRAS: {
      /* Regla 7: mientras cond  (como while) */
      const Nodo *pasos = instruccion->hijos[1];
      long vueltas = 0;
      for (;;) {
        Valor condicion;
        if (!evaluar(instruccion->hijos[0], &condicion)) return EJ_ERROR;
        if (!condicion.punto) break;
        if (++vueltas > 1000000) {
          reportar_error(FASE_EJECUCION, instruccion->linea,
                         "el 'mientras' dio más de un millón de vueltas: "
                         "parece que nunca se vuelve crudo.");
          return EJ_ERROR;
        }
        Resultado r = ejecutar_instrucciones(pasos->hijos, pasos->num_hijos,
                                             entregado);
        if (r != EJ_OK) return r;
      }
      break;
    }
    case NODO_SI: {
      /* Regla 5: se evalua la condicion y se corre uno de los dos bloques. */
      Valor condicion;
      if (!evaluar(instruccion->hijos[0], &condicion)) return EJ_ERROR;
      const Nodo *bloque = NULL;
      if (condicion.punto) {
        bloque = instruccion->hijos[1];
      } else if (instruccion->num_hijos > 2) {
        bloque = instruccion->hijos[2];
      }
      if (bloque != NULL) {
        Resultado r = ejecutar_instrucciones(bloque->hijos, bloque->num_hijos,
                                             entregado);
        if (r != EJ_OK) return r; /* error, o una entrega dentro del si */
      }
      break;
    }
    default:
      break;
    }
    if (!ok) {
      return EJ_ERROR;
    }
  }
  return EJ_OK;
}

int hornear_receta(const Nodo *receta, TablaSimbolos *tabla) {
  mesa = tabla;
  profundidad = 0;
  Valor sin_uso;
  memset(&sin_uso, 0, sizeof(sin_uso));
  Resultado resultado =
      ejecutar_instrucciones(receta->hijos, receta->num_hijos, &sin_uso);
  valor_liberar(&sin_uso);
  fflush(stdout);
  return resultado != EJ_ERROR;
}
