#pragma once

#include "Globals.h"
#include "Module.h"

#include "p2Point.h"

#include "raylib.h"
#include "Timer.h"
#include <vector>
#include <utility>

class PhysBody;
class PhysicEntity;
class Ball;
class Coche;
class PadAceleracion;


enum EstadoCarrera
{
	SEMAFORO,
	CARRERA,
	RESULTADOS
};

// Menu de la pantalla final
enum OpcionMenu
{
	OPCION_EMPEZAR,
	OPCION_COCHE,
	OPCION_SALIR
};

class ModuleGame : public Module
{
public:
	ModuleGame(Application* app, bool start_enabled = true);
	~ModuleGame();

	bool Start();
	update_status Update();
	bool CleanUp();

	void OnCollision(PhysBody* bodyA, PhysBody* bodyB) override;

	void DestroyEntity(PhysicEntity* entity);
	void DestroyBall(Ball* ball);

	// NULL if pbody is not a ball
	Ball* FindBall(PhysBody* pbody);
	bool IsMerging(Ball* ball);
	void DestroyAllEntities();
	void DrawMinimap();
	void DrawFinishLine();
	void DrawParrilla();

	// Carrera
	void EmpezarCarrera();
	void UpdateCarrera();
	void DrawCarrera();
	update_status UpdateResultados();
	int Posicion() const;
	bool TocaHierba(PhysBody* pbody) const;

public:

	std::vector<PhysicEntity*> entities;

	Texture2D circle;
	Texture2D box;
	Texture2D rick;
	Texture2D carretera;
	Texture2D fondo;
	Texture2D minimapa;
	Texture2D pad;
	Image mapa; // pista2.png en memoria, para leer sus pixeles

	Coche* coche = nullptr;     // el jugador
	std::vector<Coche*> coches; // todos. Los borra entities

	// Aspecto de los coches. skin: el elegido por el jugador
	static constexpr int NUM_SKINS = 7;
	Texture2D skins[NUM_SKINS];
	int skin = 0;

	EstadoCarrera estado = SEMAFORO;
	Timer cuenta_atras;
	int posicion_final = 0;
	int opcion = OPCION_EMPEZAR;

	std::vector<PhysBody*> barreras;
	std::vector<PadAceleracion*> pads;
	Camera2D camera = { 0 };

	uint32 bonus_fx;

	vec2<int> ray;
	bool ray_on;

	// Sensor at the bottom of the screen
	PhysBody* sensor;
	std::vector<PhysBody*> bodies_to_destroy;

	// Top view balls
	std::vector<Ball*> balls;
	Timer spawn_timer;

	// Pairs of balls that touched: merged in Update()
	std::vector<std::pair<Ball*, Ball*>> balls_to_merge;
};
