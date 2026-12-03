/*
 * ast.h - Arbol de Sintaxis Abstracta (AST) de Merengue.
 *
 * El analizador sintactico (sintactico.y) crea un nodo cada vez que
 * reconoce una regla. Cada nodo guarda:
 *   - un numero unico (id) para la tabla AST,
 *   - la clase de construccion (declaracion, asignacion, literal...),
 *   - la linea del codigo fuente (para los mensajes de error),
 *   - sus hijos, en orden.
 *
 * El tipo de dato de cada expresion (tipo_dato) lo llena despues el
 * analizador semantico.
 */
#ifndef AST_H
#define AST_H

#include "tipos.h"

typedef enum {
  NODO_RECETA,        /* raiz: el programa completo                */
  NODO_DECLARACION,   /* molde [secreto] <tipo> <nombre> [con expr] */
  NODO_ASIGNACION,    /* vierte / espolvorea / raspa                */
  NODO_SIRVE,         /* sirve expr.  (mostrar en pantalla)          */
  NODO_LITERAL,       /* 3   2,5   "texto"   'A'   dorado            */
  NODO_IDENTIFICADOR, /* uso de un molde dentro de una expresion     */
  NODO_OPERACION,     /* expr + expr, expr - expr, expr * expr ...   */
  NODO_NEGATIVO,      /* -expr                                       */
  NODO_FUNCION,       /* degustar(expr)  rebanar(expr)               */

  /* Preparaciones (funciones del usuario) */
  NODO_PREPARACION,   /* preparacion nombre(...) rinde tipo: ... fin. */
  NODO_INGREDIENTES,  /* lista de parametros de una preparacion       */
  NODO_INGREDIENTE,   /* un parametro: <tipo> <nombre>                */
  NODO_PASOS,         /* cuerpo de una preparacion                    */
  NODO_ENTREGA,       /* entrega expr.   /   entrega.                 */
  NODO_LLAMADA,       /* nombre(arg y arg ...)                        */

  /* Condicionales (Regla 5) */
  NODO_SI,            /* si cond: ... [sino ...] fin.                 */
  NODO_ENTONCES,      /* instrucciones que corren si es dorado        */
  NODO_SINO,          /* instrucciones que corren si es crudo         */
  NODO_COMPARACION,   /* a mayor que b, a igual a b, ...              */
  NODO_LOGICA,        /* a o b,  a y ademas b                         */
  NODO_NO,            /* no a                                         */

  /* Bandejas (Regla 6) */
  NODO_BANDEJA,       /* [10 y 20 y 30]                               */
  NODO_POSICION,      /* huevos[1]                                    */
  NODO_AGREGA,        /* agrega 40 a huevos.                          */

  /* Entrada y ciclos (Regla 7) */
  NODO_PIDE,          /* pide nota.   pide notas[i].                  */
  NODO_REPITE,        /* repite i desde a hasta b: ... fin.           */
  NODO_MIENTRAS       /* mientras cond: ... fin.                      */
} TipoNodo;

typedef enum {
  COMP_MAYOR,       /* mayor que          >  */
  COMP_MENOR,       /* menor que          <  */
  COMP_MAYOR_IGUAL, /* mayor o igual que  >= */
  COMP_MENOR_IGUAL, /* menor o igual que  <= */
  COMP_IGUAL,       /* igual a            == */
  COMP_DISTINTO     /* distinto de        != */
} TipoComparacion;

typedef enum { LOGICA_O, LOGICA_Y } TipoLogica;

typedef enum { ASIG_VIERTE, ASIG_ESPOLVOREA, ASIG_RASPA } TipoAsignacion;

typedef enum { FUNC_DEGUSTAR, FUNC_REBANAR, FUNC_CUANTOS, FUNC_SACA } TipoFuncion;

typedef struct Nodo {
  int id;
  TipoNodo clase;
  int linea;

  /* Tipo de la expresion. En literales lo pone el parser; en el resto
     lo calcula el analizador semantico. */
  TipoDato tipo_dato;

  /* Nombre del molde (declaracion, asignacion, identificador). */
  char *nombre;

  /* Datos propios de cada clase de nodo. */
  TipoDato tipo_declarado; /* NODO_DECLARACION, NODO_INGREDIENTE, y en
                              NODO_PREPARACION el tipo que rinde */
  int es_secreto;          /* NODO_DECLARACION */
  int es_bandeja;          /* NODO_DECLARACION: molde bandeja de ... */
  TipoAsignacion asignacion;
  char operador;           /* '+', '-', '*', '/' en NODO_OPERACION */
  TipoFuncion funcion;
  TipoComparacion comparacion; /* NODO_COMPARACION */
  TipoLogica logica;           /* NODO_LOGICA */

  /* Valor de un NODO_LITERAL. */
  union {
    int porciones;
    double tazas;
    char *betun;
    char chispa;
    int punto;
  } valor;

  /* Posicion en la tabla de simbolos del molde, ingrediente o preparacion
     al que se refiere este nodo (la pone el semantico; -1 = ninguno). */
  int simbolo;

  /* Hijos en orden (lista dinamica). */
  struct Nodo **hijos;
  int num_hijos;
  int capacidad;
} Nodo;

/* Constructores (los llama el parser). */
Nodo *nodo_receta(void);
Nodo *nodo_declaracion(int linea, int es_secreto, TipoDato tipo,
                       const char *nombre, Nodo *valor_inicial);
Nodo *nodo_asignacion(int linea, TipoAsignacion clase, Nodo *expresion,
                      const char *nombre);
/* sirve a y b y c. (recibe la lista de valores) */
Nodo *nodo_sirve(int linea, Nodo *valores);
Nodo *nodo_literal_porciones(int linea, int valor);
Nodo *nodo_literal_tazas(int linea, double valor);
Nodo *nodo_literal_betun(int linea, const char *valor);
Nodo *nodo_literal_chispa(int linea, char valor);
Nodo *nodo_literal_punto(int linea, int valor);
Nodo *nodo_identificador(int linea, const char *nombre);
Nodo *nodo_operacion(int linea, char operador, Nodo *izquierda, Nodo *derecha);
Nodo *nodo_negativo(int linea, Nodo *expresion);
Nodo *nodo_funcion(int linea, TipoFuncion funcion, Nodo *argumento);

/* Preparaciones. Una preparacion tiene dos hijos: Ingredientes y Pasos. */
Nodo *nodo_preparacion(int linea, const char *nombre, Nodo *ingredientes,
                       TipoDato rinde, Nodo *pasos);
Nodo *nodo_ingredientes(int linea);
Nodo *nodo_ingrediente(int linea, TipoDato tipo, const char *nombre);
Nodo *nodo_pasos(int linea);
Nodo *nodo_entrega(int linea, Nodo *valor); /* valor puede ser NULL */
Nodo *nodo_llamada(int linea, const char *nombre, Nodo *argumentos);
/* La lista de argumentos se arma en un nodo temporal; nodo_llamada toma
   sus hijos y lo libera. */
Nodo *nodo_lista_temporal(void);

/* Condicionales: si cond: entonces [sino ...] fin. (sino puede ser NULL) */
Nodo *nodo_si(int linea, Nodo *condicion, Nodo *entonces, Nodo *sino);
/* Convierte una lista de pasos en un bloque Entonces o Sino. */
Nodo *nodo_bloque(TipoNodo clase, Nodo *pasos);
Nodo *nodo_comparacion(int linea, TipoComparacion comparacion, Nodo *izquierda,
                       Nodo *derecha);
Nodo *nodo_logica(int linea, TipoLogica logica, Nodo *izquierda, Nodo *derecha);
Nodo *nodo_no(int linea, Nodo *expresion);

const char *comparacion_texto(TipoComparacion comparacion);

/* Bandejas: [a y b y c] (lista puede ser NULL = bandeja vacia),
   nombre[indice] y  agrega valor a nombre. */
Nodo *nodo_bandeja(int linea, Nodo *lista);
Nodo *nodo_posicion(int linea, const char *nombre, Nodo *indice);
Nodo *nodo_agrega(int linea, Nodo *valor, const char *nombre);

/* Entrada y ciclos. indice puede ser NULL. */
Nodo *nodo_pide(int linea, const char *nombre, Nodo *indice);
Nodo *nodo_repite(int linea, const char *variable, Nodo *desde, Nodo *hasta,
                  Nodo *pasos);
Nodo *nodo_mientras(int linea, Nodo *condicion, Nodo *pasos);

void nodo_agregar_hijo(Nodo *padre, Nodo *hijo);

/* Numera los nodos en preorden (1, 2, 3...) para la tabla AST. */
void ast_numerar(Nodo *raiz);

/* Dibuja el arbol con ramas (├── └──). */
void ast_imprimir_arbol(const Nodo *raiz);

/* Imprime la tabla AST: un renglon por nodo con su padre e hijos. */
void ast_imprimir_tabla(const Nodo *raiz);

/* Texto corto que describe el nodo, p. ej. "Operacion(*)". */
void ast_describir(const Nodo *nodo, char *destino, int tamano);

const char *ast_nombre_clase(TipoNodo clase);

void ast_liberar(Nodo *nodo);

#endif
