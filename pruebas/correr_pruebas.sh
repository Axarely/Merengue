#!/bin/sh
# Corre cada receta de ejemplos/ y programas/ con -q y compara la salida con
# pruebas/esperado/. Si existe programas/entradas/<nombre>.txt, se usa como
# lo que el usuario escribe con el teclado.
# Uso: sh pruebas/correr_pruebas.sh                (desde la carpeta del proyecto)
#      sh pruebas/correr_pruebas.sh --actualizar   (regenera las salidas esperadas)

pasaron=0
fallaron=0

for receta in ejemplos/*.mrg programas/*.mrg; do
  [ -f "$receta" ] || continue
  nombre=$(basename "$receta" .mrg)
  esperado="pruebas/esperado/$nombre.txt"
  entrada="programas/entradas/$nombre.txt"
  [ -f "$entrada" ] || entrada=/dev/null
  obtenido=$(./merengue -q "$receta" < "$entrada" 2>&1; echo "codigo de salida: $?")

  if [ "$1" = "--actualizar" ]; then
    printf '%s\n' "$obtenido" > "$esperado"
    echo "actualizado  $esperado"
    continue
  fi

  if [ -f "$esperado" ] && [ "$(cat "$esperado")" = "$obtenido" ]; then
    echo "OK     $receta"
    pasaron=$((pasaron + 1))
  else
    echo "FALLO  $receta"
    printf '%s\n' "$obtenido" | diff "$esperado" - 2>/dev/null | head -20
    fallaron=$((fallaron + 1))
  fi
done

if [ "$1" != "--actualizar" ]; then
  echo ""
  echo "Pruebas: $pasaron correctas, $fallaron con fallos"
  [ "$fallaron" -eq 0 ]
fi
