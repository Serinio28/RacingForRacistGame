#include "Globals.h"
#include "Application.h"
#include "ModuleRender.h"
#include "ModuleGame.h"
#include "ModuleAudio.h"
#include "ModulePhysics.h"
#include "Track.h"

#include <algorithm>
#include <cfloat>
#include <cmath>


Timer temporizador;

// Mapa: posicion y tamano en el mundo, en pixeles
const float MAP_SCALE = 7.5f; // veces el tamano de la pantalla
const Rectangle MAP_RECT = { -(float)SCREEN_WIDTH, -(float)SCREEN_HEIGHT, SCREEN_WIDTH * MAP_SCALE, SCREEN_HEIGHT * MAP_SCALE };

// Linea de salida: delante de la parrilla, de borde a borde de la carretera (0..1)
const float FINISH_X = 0.4575f;
const float FINISH_TOP = 0.7145f;
const float FINISH_BOTTOM = 0.7708f;

// Carrera
const int VUELTAS = 3;
const int NUM_CPUS = 3;
const int CUENTA_ATRAS = 3; // segundos

// Parrilla: la pole es el puesto 0. El jugador sale el ultimo
const float GRID_FIRST = 130.0f;   // pixeles de la linea al primer coche
const float GRID_SPACING = 100.0f; // pixeles entre puestos
const float GRID_SIDE = 110.0f;    // pixeles desde el centro de la carretera

// Punto del centro de la carretera, en pixeles del mundo. Da la vuelta al circuito
static Vector2 PuntoPista(int i)
{
	const TrackPoint& p = CENTRO[((i % CENTRO_SIZE) + CENTRO_SIZE) % CENTRO_SIZE];
	return Vector2{ MAP_RECT.x + p.x * MAP_RECT.width, MAP_RECT.y + p.y * MAP_RECT.height };
}

// Direccion de la carretera en ese punto, en radianes
static float AnguloPista(int i)
{
	Vector2 a = PuntoPista(i - 1), b = PuntoPista(i + 1);
	return atan2f(b.y - a.y, b.x - a.x);
}

// Angulo equivalente entre -PI y PI
static float NormalizarAngulo(float angle)
{
	return atan2f(sinf(angle), cosf(angle));
}

static Vector2 PuestoParrilla(int puesto)
{
	Vector2 linea = PuntoPista(0);
	return Vector2{ linea.x - GRID_FIRST - puesto * GRID_SPACING, linea.y + (puesto % 2 == 0 ? -GRID_SIDE : GRID_SIDE) };
}

static const char* TextoTiempo(double seconds)
{
	return TextFormat("%d:%05.2f", (int)seconds / 60, seconds - 60 * ((int)seconds / 60));
}

static void DrawTextCentrado(const char* text, int y, int size, Color color)
{
	DrawText(text, (SCREEN_WIDTH - MeasureText(text, size)) / 2, y, size, color);
}

// Minimapa: zona del mapa que se ve (0..1, solo el circuito) y posicion en pantalla
const Rectangle MINIMAP_AREA = { 0.115f, 0.20f, 0.77f, 0.60f };
const float MINIMAP_WIDTH = 420.0f;
const float MINIMAP_MARGIN = 20.0f;

// Only balls of the same colour merge
enum BallColor
{
	BALL_RED,
	BALL_BLUE,
	BALL_GHOST
};

enum CarColor
{
	CAR_RED,
	CAR_BLUE,
	CAR_BLACK
};

// TODO 5: Category flags, one bit each. Keep 0x0001 for DEFAULT: the rest of the scene
enum PhysicCategory
{
	CATEGORY_DEFAULT = 1 << 0,
	CATEGORY_RED = 1 << 1,
	CATEGORY_BLUE = 1 << 2,
	CATEGORY_GHOST = 1 << 3
};

// TODO 8: Same negative group: never collide with each other
enum PhysicGroup
{
	GROUP_GHOSTS = -1
};

// Base class for everything in the scene that has a physics body
class PhysicEntity
{
protected:

	PhysicEntity(PhysBody* _body)
		: body(_body)
	{

	}

public:
	virtual ~PhysicEntity() = default;

	// Draw the entity at the position of its body
	virtual void Update() = 0;

public:
	PhysBody* body;
};

class Circle : public PhysicEntity
{
public:
	Circle(ModulePhysics* physics, int _x, int _y, Texture2D _texture)
		: PhysicEntity(physics->CreateCircle(_x, _y, 25))
		, texture(_texture)
	{

	}

	void Update() override
	{
		int x, y;
		body->GetPosition(x, y);

		// Red when the mouse is inside the body
		Color tint = body->Contains(GetMouseX(), GetMouseY()) ? RED : WHITE;

		// Box2D positions are the center of the body: draw the texture around its center
		Rectangle source = { 0.0f, 0.0f, (float)texture.width, (float)texture.height };
		Rectangle dest = { (float)x, (float)y, (float)texture.width, (float)texture.height };
		Vector2 origin = { (float)texture.width / 2.0f, (float)texture.height / 2.0f };
		DrawTexturePro(texture, source, dest, origin, body->GetRotation() * RAD2DEG, tint);
	}

private:
	Texture2D texture;
};

class Box : public PhysicEntity
{
public:
	Box(ModulePhysics* physics, int _x, int _y, Texture2D _texture)
		: PhysicEntity(physics->CreateRectangle(_x, _y, 50, 25))
		, texture(_texture)
	{

	}

	void Update() override
	{
		int x, y;
		body->GetPosition(x, y);

		Color tint = body->Contains(GetMouseX(), GetMouseY()) ? RED : WHITE;

		Rectangle source = { 0.0f, 0.0f, (float)texture.width, (float)texture.height };
		Rectangle dest = { (float)x, (float)y, (float)texture.width, (float)texture.height };
		Vector2 origin = { (float)texture.width / 2.0f, (float)texture.height / 2.0f };
		DrawTexturePro(texture, source, dest, origin, body->GetRotation() * RAD2DEG, tint);
	}

private:
	Texture2D texture;
};

// Top view ball: random mass and colour, pushed to the right, rubs against the floor
class Ball : public PhysicEntity
{
public:
	// Same push for every ball: a = F / m, heavier balls accelerate less
	const float push_force = 100.0f; // N, to the right

	// Seconds before the ball is destroyed
	const double lifetime = 10.0;

	// TODO 1: Initial velocity, in m/s
	// TODO 7: Send the collision filter of its colour
	Ball(ModulePhysics* physics, int _x, int _y, float _mass, BallColor _color, Texture2D _texture, b2Vec2 velocity = b2Vec2_zero)
		: PhysicEntity(physics->CreateCircle(_x, _y, Radius(_mass), Density(_mass), Category(_color), Mask(_color), Group(_color)))
		, mass(_mass)
		, color(_color)
		, texture(_texture)
	{
		body->body->SetLinearVelocity(velocity);
	}

	// Heavier balls are bigger
	// Same material: area grows with mass, so radius grows with sqrt(mass)
	// 1 kg -> 10 px, 100 kg -> 100 px
	static int Radius(float mass)
	{
		return (int)(10.0f * sqrtf(mass));
	}

	// mass = density * area, area in m^2
	static float Density(float mass)
	{
		float radius = PIXEL_TO_METERS(Radius(mass));
		return mass / (b2_pi * radius * radius);
	}

	// TODO 7: Red balls collide with red balls, ghosts and the scene. Same for blue
	// Ghosts collide with everything
	static uint16 Category(BallColor color)
	{
		switch (color)
		{
		case BALL_RED: return CATEGORY_RED;
		case BALL_BLUE: return CATEGORY_BLUE;
		default: return CATEGORY_GHOST;
		}
	}

	static uint16 Mask(BallColor color)
	{
		switch (color)
		{
		case BALL_RED: return CATEGORY_DEFAULT | CATEGORY_RED | CATEGORY_GHOST;
		case BALL_BLUE: return CATEGORY_DEFAULT | CATEGORY_BLUE | CATEGORY_GHOST;
		default: return CATEGORY_DEFAULT | CATEGORY_RED | CATEGORY_BLUE | CATEGORY_GHOST;
		}
	}

	// TODO 8: Ghosts share a negative group: they never touch each other, whatever their mask says
	static int16 Group(BallColor color)
	{
		return (color == BALL_GHOST) ? GROUP_GHOSTS : 0;
	}

	Color Tint() const
	{
		switch (color)
		{
		case BALL_RED: return Color{ 255, 110, 110, 255 };
		case BALL_BLUE: return Color{ 110, 150, 255, 255 };
		default: return Fade(WHITE, 0.4f);
		}
	}

	void Update() override
	{
		int x, y;
		body->GetPosition(x, y);

		int radius = Radius(mass);

		Rectangle source = { 0.0f, 0.0f, (float)texture.width, (float)texture.height };
		Rectangle dest = { (float)x, (float)y, (float)radius * 2.0f, (float)radius * 2.0f };
		Vector2 origin = { (float)radius, (float)radius };
		DrawTexturePro(texture, source, dest, origin, body->GetRotation() * RAD2DEG, Tint());

		const char* text = TextFormat("%d kg", (int)mass);
		DrawText(text, x - MeasureText(text, 20) / 2, y - 10, 20, BLACK);
	}

public:
	float mass;
	BallColor color;
	Timer life;

private:
	Texture2D texture;
};




class Coche : public PhysicEntity
{
public:
	// Same push for every ball: a = F / m, heavier balls accelerate less
	const float push_force = 0.0f; // N, to the right

	float speed = 0;
	float maxspeed = 20;
	bool H = false;

	// En la hierba: mas frenado y menos velocidad
	const float grass_damping = 2.5f;
	const float grass_max_speed = 15.0f;
	bool en_hierba = false;

	// Impulso de los pads de aceleracion, en N*s
	const float boost_impulse = 38.0f;

	// Pad que esta pisando, para que solo empuje una vez
	const PhysicEntity* pad = nullptr;

	// Carrera
	bool en_marcha = false;       // false: parado en la parrilla
	int indice_pista = 0;         // punto de CENTRO mas cercano
	int recorrido = 0;            // puntos recorridos desde la linea de salida
	std::vector<double> vueltas;  // segundos de cada vuelta

	// Solo CPU
	bool es_cpu = false;
	float potencia = 0.0f;        // impulso por frame en las rectas
	float carril = 0.0f;          // pixeles desde el centro de la carretera
	int frames_parado = 0;
	int recorrido_anterior = 0;

	// Sigue el punto mas cercano de la pista. Solo busca alrededor del anterior: no salta a otro tramo
	void ActualizarRecorrido()
	{
		b2Vec2 position = body->body->GetPosition();
		int best = 0;
		float best_distance = FLT_MAX;
		for (int i = -4; i <= 8; ++i)
		{
			Vector2 p = PuntoPista(indice_pista + i);
			float distance = hypotf(p.x - position.x * PIXELS_PER_METER, p.y - position.y * PIXELS_PER_METER);
			if (distance < best_distance)
			{
				best_distance = distance;
				best = i;
			}
		}
		indice_pista = (indice_pista + best + CENTRO_SIZE) % CENTRO_SIZE;
		recorrido += best;
	}

	// Empujon en la direccion del pad
	void Boost(b2Vec2 direction)
	{
		body->body->ApplyLinearImpulseToCenter(boost_impulse * direction, true);
	}

	// Seconds before the ball is destroyed
	const double lifetime = 10.0;

	// TODO 1: Initial velocity, in m/s
	// TODO 7: Send the collision filter of its colour
	Coche(ModulePhysics* physics, int _x, int _y, Texture2D _texture, b2Vec2 velocity = b2Vec2_zero)
		: PhysicEntity(physics->CreateRectangle(_x, _y, 32, 18))
		, Coche_Rojo(_texture)
	{
		body->body->SetLinearVelocity(velocity);

	}

	// Heavier balls are bigger
	// Same material: area grows with mass, so radius grows with sqrt(mass)
	// 1 kg -> 10 px, 100 kg -> 100 px
	static int Radius(float mass)
	{
		return (int)(10.0f * sqrtf(mass));
	}

	// mass = density * area, area in m^2
	static float Density(float mass)
	{
		float radius = PIXEL_TO_METERS(Radius(mass));
		return mass / (b2_pi * radius * radius);
	}

	// TODO 7: Red balls collide with red balls, ghosts and the scene. Same for blue
	// Ghosts collide with everything
	static uint16 Category(CarColor color2)
	{
		switch (color2)
		{
		case CAR_RED: return CATEGORY_RED;
		case CAR_BLUE: return CATEGORY_BLUE;
		default: return CATEGORY_GHOST;
		}
	}

	static uint16 Mask(CarColor color2)
	{
		switch (color2)
		{
		case CAR_RED: return CATEGORY_DEFAULT | CATEGORY_RED | CATEGORY_GHOST;
		case CAR_BLUE: return CATEGORY_DEFAULT | CATEGORY_BLUE | CATEGORY_GHOST;
		default: return CATEGORY_DEFAULT | CATEGORY_RED | CATEGORY_BLUE | CATEGORY_GHOST;
		}
	}

	// TODO 8: Ghosts share a negative group: they never touch each other, whatever their mask says
	static int16 Group(CarColor color2)
	{
		return (color2 == CAR_BLACK) ? GROUP_GHOSTS : 0;
	}

	Color Tint() const
	{
		switch (color2)
		{
		case CAR_RED: return Color{ 255, 110, 110, 255 };
		case CAR_BLUE: return Color{ 110, 150, 255, 255 };
		default: return Fade(WHITE, 0.4f);
		}
	}

	void Update() override
	{
		Draw();

		if (en_marcha)
		{
			if (es_cpu) ControlCPU();
			else ControlJugador();
			FrenarEnHierba();
		}

		if (!es_cpu)
			DrawHUD();
	}

	void Draw()
	{
		int x, y;
		body->GetPosition(x, y);

		Rectangle source = { 0.0f, 0.0f, (float)Coche_Rojo.width, (float)Coche_Rojo.height };
		Rectangle dest = { (float)x, (float)y, 2 * (float)Coche_Rojo.width, 2 * (float)Coche_Rojo.height };
		Vector2 origin = { 2*(float)Coche_Rojo.width / 2.0f, 2*(float)Coche_Rojo.height / 2.0f };
		DrawTexturePro(Coche_Rojo, source, dest, origin, body->GetRotation() * RAD2DEG, WHITE);
	}

	void FrenarEnHierba()
	{
		if (!en_hierba)
			return;

		body->body->SetLinearDamping(std::max(body->body->GetLinearDamping(), grass_damping));
		if (speed > grass_max_speed) speed -= 0.5f;
	}

	// Va hacia un punto de la carretera por delante y frena segun la curva que viene
	void ControlCPU()
	{
		b2Vec2 position = body->body->GetPosition();
		b2Vec2 velocity = body->body->GetLinearVelocity();
		float v = velocity.Length();
		float angle = body->GetRotation();

		int lejos = 3 + (int)(v * 0.35f);
		float road = AnguloPista(indice_pista + lejos);
		Vector2 target = PuntoPista(indice_pista + lejos);
		target.x -= sinf(road) * carril;
		target.y += cosf(road) * carril;

		// Corrige tambien el derrape: la direccion en la que se mueve de verdad
		float wanted = atan2f(target.y - position.y * PIXELS_PER_METER, target.x - position.x * PIXELS_PER_METER);
		float slide = (v > 2.0f) ? NormalizarAngulo(wanted - atan2f(velocity.y, velocity.x)) : 0.0f;
		float error = NormalizarAngulo(wanted + 0.6f * slide - angle);

		// Como mucho gira igual que el jugador con SHIFT
		float turn = std::min(std::max(error * 0.3f, -0.11f), 0.11f);
		body->body->ApplyAngularImpulse(turn, true);

		float curve = fabsf(NormalizarAngulo(AnguloPista(indice_pista + lejos * 2) - AnguloPista(indice_pista + 1)));
		float impulse = potencia * (1.0f - 0.55f * std::min(curve / 1.2f, 1.0f));

		// Frena si va mas rapido de lo que llegaria con ese impulso
		bool too_fast = v > 1.2f * impulse / (body->body->GetMass() * PHYSICS_DT);
		body->body->SetLinearDamping(too_fast ? 2.5f : 1.0f);
		body->body->SetAngularDamping(10);
		body->body->ApplyLinearImpulseToCenter(impulse * b2Vec2(cosf(angle), sinf(angle)), true);

		// Atascado: vuelve al centro de la carretera
		if (recorrido > recorrido_anterior)
		{
			recorrido_anterior = recorrido;
			frames_parado = 0;
		}
		else if (++frames_parado > 240)
		{
			Vector2 p = PuntoPista(indice_pista);
			body->body->SetTransform(b2Vec2(PIXEL_TO_METERS(p.x), PIXEL_TO_METERS(p.y)), AnguloPista(indice_pista));
			body->body->SetLinearVelocity(b2Vec2_zero);
			recorrido_anterior = recorrido;
			frames_parado = 0;
		}
	}

	void ControlJugador()
	{
		b2Vec2 direction = { cosf(body->GetRotation()), sinf(body->GetRotation()) };
		//b2Vec2 L = { sinf(body->GetRotation()), -cosf(body->GetRotation()) };
		//b2Vec2 R = { -sinf(body->GetRotation()), cosf(body->GetRotation()) };

		body->body->ApplyForceToCenter(speed * direction, true);
		body->body->SetAngularDamping(10);
		if (IsKeyDown(KEY_SPACE)) body->body->SetLinearDamping(3), (speed>0) ? speed-=0.2 : speed = 0;
		else if (IsKeyDown(KEY_LEFT_SHIFT)) body->body->SetLinearDamping(2);
		else body->body->SetLinearDamping(1);
	
		if (IsKeyPressed(KEY_E) && maxspeed <= 40 && speed >= maxspeed-5) maxspeed+=20, (maxspeed == 10) ? maxspeed = 20 : maxspeed += 0;
		if (IsKeyPressed(KEY_Q) && maxspeed >= 20 && speed <= maxspeed-15) maxspeed -= 20, (maxspeed == 0) ? maxspeed = -10 : maxspeed += 0;

		if (IsKeyDown(KEY_W)) {
			if (maxspeed < 0) {
				if (speed > maxspeed) speed -= 0.1;
			}
			else if (speed < maxspeed) (speed>=maxspeed-25) ? speed += 0.3 : speed += 0.05;
			else speed -= 0.1;
		}
		else if (speed != 0) (speed < 0) ? speed += 0.1 : speed -= 0.2;
		
		if (IsKeyDown(KEY_D)) {
			body->body->ApplyAngularImpulse(0.04, true);
			if (IsKeyDown(KEY_LEFT_SHIFT)) body->body->ApplyAngularImpulse(0.07, true);
		}
		if (IsKeyDown(KEY_A)) {
			body->body->ApplyAngularImpulse(-0.04, true);
			if (IsKeyDown(KEY_LEFT_SHIFT)) body->body->ApplyAngularImpulse(-0.07, true);
		}
		if (IsKeyPressed(KEY_H)) H = !H;
		//if (IsKeyDown(KEY_D)) body->body->ApplyForce(0.1*R, {15 * cosf(body->GetRotation()),15 * sinf(body->GetRotation()) }, true);
		//if (IsKeyDown(KEY_A)) body->body->ApplyForce(0.1*L, { 15 * cosf(body->GetRotation()),15 * sinf(body->GetRotation()) }, true);
		//DrawCircle(x+15 * cosf(body->GetRotation()), y+15 * sinf(body->GetRotation()),2,BLUE);
	}

	void DrawHUD()
	{
		int x, y;
		body->GetPosition(x, y);
		if (H) {
			DrawText(TextFormat("Speed: %.2f", speed), x - 800, y +260, 20, WHITE);
			DrawText(TextFormat("Max Speed: %.2f", maxspeed), x - 800, y + 240, 20, WHITE);
		}
		DrawText(TextFormat("Tiempo: %.2f", en_marcha ? temporizador.ReadSec() : 0.0), x - 950, y-500, 20, WHITE);
		//________________________________________________________________________________________________________________________________________________DRAW
		DrawCircle(x-700,y+500,200,BLACK);
		DrawCircle(x-700,y+500,190,DARKGRAY);
		DrawRectanglePro({ (float)x - 880, (float)y + 500, 20,10 }, { 0,0 }, { 0 }, WHITE);
		DrawRectanglePro({ (float)x - 700 -180 * cosf(60*DEG2RAD), (float)y + 500 - 180*sinf(60*DEG2RAD), 20,10}, {0,0}, {60}, WHITE);
		DrawRectanglePro({ (float)x - 700 - 180 * cosf(125 * DEG2RAD), (float)y + 500 - 180 * sinf(125 * DEG2RAD), 20,10 }, { 0,0 }, { 125 }, WHITE);
		DrawRectanglePro({ (float)x - 540, (float)y + 500, 20,10 }, { 0,0 }, { 0 }, WHITE);
		DrawRectanglePro({ (float)x - 700, (float)y + 500, 150, 5 }, { 0,0 }, {175 + 0.052f * 170 * std::min(body->body->GetLinearVelocity().Length(), 22.0f) }, RED);
		
		DrawRectangle(x + 600, y + 300, 350, 250, BLACK);
		DrawRectangle(x + 610, y + 310, 330, 220, DARKGRAY);
		DrawRectangle(x + 650, y + 400, 250, 10, BLACK);
		DrawRectangle(x + 650, y + 410, 10, 50, BLACK);
		DrawText(TextFormat("R"), x + 650, y + 470, 20, BLACK);
		DrawRectangle(x + 890, y + 350, 10, 50, BLACK);
		DrawText(TextFormat("3"), x + 890, y + 320, 20, BLACK);
		DrawRectangle(x + 800, y + 410, 10, 50, BLACK);
		DrawText(TextFormat("2"), x + 800, y + 470, 20, BLACK);
		DrawRectangle(x + 730, y + 350, 10, 50, BLACK);
		DrawText(TextFormat("1"), x + 730, y + 320, 20, BLACK);
		switch ((int)maxspeed)
		{
		case -10:
			DrawCircle(x + 655, y + 435, 15, GRAY);
			break;
		case 20:
			DrawCircle(x + 735, y + 375, 15, GRAY);
			break;
		case 40:
			DrawCircle(x + 805, y + 435, 15, GRAY);
			break;
		case 60:
			DrawCircle(x + 895, y + 375, 15, GRAY);
			break;
		default:
			DrawCircle(x + 775, y + 405, 15, GRAY);
			break;
		}



		if (IsKeyPressed(KEY_F11)) ToggleFullscreen(),SetWindowPosition(0,0);
	}

public:
	float mass;
	CarColor color2;

	Texture2D GetTexture() const { return Coche_Rojo; }

private:
	Texture2D Coche_Rojo;
};




// Pivot 0, 0
const int puntos_carretera[64] = {
	14, 36,
	42, 40,
	40, 0,
	75, 30,
	88, 4,
	94, 39,
	111, 36,
	104, 58,
	107, 62,
	117, 67,
	109, 73,
	110, 85,
	106, 91,
	109, 99,
	103, 104,
	100, 115,
	106, 121,
	103, 125,
	98, 126,
	95, 137,
	83, 147,
	67, 147,
	53, 140,
	46, 132,
	34, 136,
	38, 126,
	23, 123,
	30, 114,
	10, 102,
	29, 90,
	0, 75,
	30, 62
};

class Carretera : public PhysicEntity
{
public:
	Carretera(ModulePhysics* physics, int _x, int _y, Texture2D _texture)
		: PhysicEntity(physics->CreateChain(_x, _y, puntos_carretera, 64))
		, texture(_texture)
	{

	}

	void Update() override
	{
		int x, y;
		body->GetPosition(x, y);

		// Chains have no volume: Contains() is never true for them
		Color tint = body->Contains(GetMouseX(), GetMouseY()) ? RED : WHITE;

		DrawTextureEx(texture, Vector2{ (float)x, (float)y }, body->GetRotation() * RAD2DEG, 1.0f, tint);
	}

private:
	Texture2D texture;
};

// Pad en el suelo: acelera el coche al pisarlo. Animacion de 5 frames
class PadAceleracion : public PhysicEntity
{
public:
	static const int width = 180;
	static const int height = 110;
	static const int frames = 5;
	const double frame_time = 0.08; // segundos

	PadAceleracion(ModulePhysics* physics, int _x, int _y, float angle, Texture2D _texture)
		: PhysicEntity(physics->CreateRectangleSensor(_x, _y, width / 2, height / 2, angle))
		, texture(_texture)
	{

	}

	void Update() override
	{
		int x, y;
		body->GetPosition(x, y);

		int frame = (int)(GetTime() / frame_time) % frames;
		float frame_width = (float)texture.width / frames;

		Rectangle source = { frame * frame_width, 0.0f, frame_width, (float)texture.height };
		Rectangle dest = { (float)x, (float)y, (float)width, (float)height };
		DrawTexturePro(texture, source, dest, Vector2{ width / 2.0f, height / 2.0f }, body->GetRotation() * RAD2DEG, WHITE);
	}

	// Solo una vez cada vez que el coche entra en el pad
	void Check(Coche* coche)
	{
		int x, y;
		coche->body->GetPosition(x, y);
		bool inside = body->Contains(x, y);
		if (inside && coche->pad != this)
		{
			coche->Boost(b2Vec2(cosf(body->GetRotation()), sinf(body->GetRotation())));
			coche->pad = this;
		}
		else if (!inside && coche->pad == this)
		{
			coche->pad = nullptr;
		}
	}

private:
	Texture2D texture;
};

ModuleGame::ModuleGame(Application* app, bool start_enabled) : Module(app, start_enabled)
{
	ray_on = false;
	ray.x = ray.y = 0;
	sensor = NULL;
}

ModuleGame::~ModuleGame()
{
}

// Load assets
bool ModuleGame::Start()
{
	LOG("Loading Intro assets");
	bool ret = true;

	App->renderer->camera.x = App->renderer->camera.y = 0;

	circle = LoadTexture("Assets/wheel.png");
	box = LoadTexture("Assets/crate.png");
	rick = LoadTexture("Assets/rick_head.png");
	carretera = LoadTexture("Assets/carretera.jpg");
	fondo = LoadTexture("Assets/pista2_hd.png");
	SetTextureFilter(fondo, TEXTURE_FILTER_BILINEAR);

	// El minimapa usa la imagen pequena, con mipmaps para que no parpadee al reducirla
	// Tambien se guarda en memoria para saber donde hay hierba
	mapa = LoadImage("Assets/pista2.png");
	minimapa = LoadTextureFromImage(mapa);
	GenTextureMipmaps(&minimapa);
	SetTextureFilter(minimapa, TEXTURE_FILTER_TRILINEAR);

	bonus_fx = App->audio->LoadFx("Assets/bonus.wav");

	spawn_timer.Start();
	const char* files[NUM_SKINS] = { "rojo", "azul", "verde", "naranja", "rosa", "gris", "italia" };
	for (int i = 0; i < NUM_SKINS; ++i)
	{
		skins[i] = LoadTexture(TextFormat("Assets/coche_%s.png", files[i]));
	}

	pad = LoadTexture("Assets/pad_aceleracion.png");
	SetTextureFilter(pad, TEXTURE_FILTER_BILINEAR);
	for (const TrackPad& p : PADS)
	{
		pads.push_back(new PadAceleracion(App->physics, (int)(MAP_RECT.x + p.x * MAP_RECT.width), (int)(MAP_RECT.y + p.y * MAP_RECT.height), p.angle * DEG2RAD, pad));
	}

	camera.offset = { SCREEN_WIDTH / 2.0f, SCREEN_HEIGHT / 2.0f };
	camera.rotation = 0.0f;
	camera.zoom = 1.0f;

	EmpezarCarrera();

	

	return ret;
}

// Unload assets
bool ModuleGame::CleanUp()
{
	LOG("Unloading Intro scene");

	DestroyAllEntities();

	for (PadAceleracion* p : pads)
	{
		App->physics->DestroyBody(p->body);
		delete p;
	}
	pads.clear();

	App->physics->DestroyBody(sensor);
	sensor = NULL;

	UnloadTexture(circle);
	UnloadTexture(box);
	UnloadTexture(rick);
	UnloadTexture(carretera);
	UnloadTexture(fondo);
	UnloadTexture(minimapa);
	UnloadTexture(pad);
	for (Texture2D& texture : skins)
	{
		UnloadTexture(texture);
	}
	UnloadImage(mapa);

	return true;
}

// Update: draw background
update_status ModuleGame::Update()
{
	// Destroy the bodies that touched the sensor
	for (PhysBody* body : bodies_to_destroy)
	{
		for (PhysicEntity* entity : entities)
		{
			if (entity->body == body)
			{
				DestroyEntity(entity);
				break;
			}
		}
	}
	bodies_to_destroy.clear();

	// TODO 3: Merge the balls that touched: destroy both, create one with the sum of the masses

	if (IsKeyPressed(KEY_BACKSPACE))
	{
		DestroyAllEntities();
	}

	if (estado == RESULTADOS)
		return UpdateResultados();

	UpdateCarrera();

	// Prepare for raycast ------------------------------------------------------

	if (coche != nullptr)
	{
		int cx, cy;
		coche->body->GetPosition(cx, cy);
		camera.target = { (float)cx, (float)cy };
	}

	Vector2 mouse_world = GetScreenToWorld2D(GetMousePosition(), camera);
	vec2i mouse;
	mouse.x = (int)mouse_world.x;
	mouse.y = (int)mouse_world.y;
	int ray_hit = ray.DistanceTo(mouse);

	vec2f normal(0.0f, 0.0f);

	// All draw functions ------------------------------------------------------

	BeginMode2D(camera);

	// Fondo: se dibuja primero
	Rectangle origen = { 0.0f, 0.0f, (float)fondo.width, (float)fondo.height };
	DrawTexturePro(fondo, origen, MAP_RECT, Vector2{ 0.0f, 0.0f }, 0.0f, WHITE);

	DrawFinishLine();
	DrawParrilla();

	for (PadAceleracion* p : pads)
	{
		p->Update();
	}

	for (Ball* ball : balls)
	{
		ball->Update();
	}

	for (PhysicEntity* entity : entities)
	{
		entity->Update();

		// Keep the closest hit
		if (ray_on)
		{
			vec2f hit_normal(0.0f, 0.0f);
			int hit = entity->body->RayCast(ray.x, ray.y, mouse.x, mouse.y, hit_normal.x, hit_normal.y);
			if (hit >= 0 && hit < ray_hit)
			{
				ray_hit = hit;
				normal = hit_normal;
			}
		}
	}

	// ray -----------------
	if (ray_on == true)
	{
		vec2f destination((float)(mouse.x - ray.x), (float)(mouse.y - ray.y));
		destination.Normalize();
		destination *= (float)ray_hit;

		DrawLine(ray.x, ray.y, (int)(ray.x + destination.x), (int)(ray.y + destination.y), RED);

		if (normal.x != 0.0f || normal.y != 0.0f)
		{
			DrawLine((int)(ray.x + destination.x), (int)(ray.y + destination.y), (int)(ray.x + destination.x + normal.x * 25.0f), (int)(ray.y + destination.y + normal.y * 25.0f), Color{ 100, 255, 100, 255 });
		}
	}

	EndMode2D();

	DrawMinimap();
	DrawCarrera();

	DrawText(TextFormat("Static (S): %.1f   Dynamic (D): %.1f", App->physics->static_friction, App->physics->dynamic_friction), 10, SCREEN_HEIGHT - 30, 20, BLACK);

	return UPDATE_CONTINUE;
}

// Linea de salida a cuadros blancos y negros
void ModuleGame::DrawFinishLine()
{
	const int rows = 12;
	const int columns = 3;

	float top = MAP_RECT.y + FINISH_TOP * MAP_RECT.height;
	float size = (FINISH_BOTTOM - FINISH_TOP) * MAP_RECT.height / rows;
	float left = MAP_RECT.x + FINISH_X * MAP_RECT.width - columns * size / 2.0f;

	for (int i = 0; i < rows; ++i)
	{
		for (int j = 0; j < columns; ++j)
		{
			DrawRectangleRec(Rectangle{ left + j * size, top + i * size, size, size }, (i + j) % 2 == 0 ? WHITE : BLACK);
		}
	}
}

// True si alguna esquina del coche esta sobre un pixel verde del mapa
bool ModuleGame::TocaHierba(PhysBody* pbody) const
{
	const b2Vec2 corners[4] = { { 28, 18 }, { 28, -18 }, { -28, 18 }, { -28, -18 } }; // pixeles, desde el centro

	for (const b2Vec2& corner : corners)
	{
		b2Vec2 p = pbody->body->GetWorldPoint(METER_PER_PIXEL * corner);
		int x = (int)((p.x * PIXELS_PER_METER - MAP_RECT.x) / MAP_RECT.width * mapa.width);
		int y = (int)((p.y * PIXELS_PER_METER - MAP_RECT.y) / MAP_RECT.height * mapa.height);

		// Fuera del mapa tambien frena
		if (x < 0 || y < 0 || x >= mapa.width || y >= mapa.height)
			return true;

		Color color = GetImageColor(mapa, x, y);
		if (color.g > 100 && color.r < 50 && color.b < 50)
			return true;
	}
	return false;
}

// Minimapa arriba a la derecha: el circuito y el coche. En coordenadas de pantalla
void ModuleGame::DrawMinimap()
{
	// Misma proporcion que la zona del mapa que muestra
	float height = MINIMAP_WIDTH * (MINIMAP_AREA.height * MAP_RECT.height) / (MINIMAP_AREA.width * MAP_RECT.width);
	Rectangle dest = { SCREEN_WIDTH - MINIMAP_WIDTH - MINIMAP_MARGIN, MINIMAP_MARGIN, MINIMAP_WIDTH, height };
	Rectangle source = { MINIMAP_AREA.x * minimapa.width, MINIMAP_AREA.y * minimapa.height, MINIMAP_AREA.width * minimapa.width, MINIMAP_AREA.height * minimapa.height };

	DrawRectangleRec(Rectangle{ dest.x - 4.0f, dest.y - 4.0f, dest.width + 8.0f, dest.height + 8.0f }, BLACK);
	DrawTexturePro(minimapa, source, dest, Vector2{ 0.0f, 0.0f }, 0.0f, WHITE);

	// Linea de salida
	float line_x = dest.x + (FINISH_X - MINIMAP_AREA.x) / MINIMAP_AREA.width * dest.width;
	float line_top = dest.y + (FINISH_TOP - MINIMAP_AREA.y) / MINIMAP_AREA.height * dest.height;
	float line_bottom = dest.y + (FINISH_BOTTOM - MINIMAP_AREA.y) / MINIMAP_AREA.height * dest.height;
	DrawRectangleRec(Rectangle{ line_x - 1.5f, line_top, 3.0f, line_bottom - line_top }, WHITE);

	// El jugador se dibuja el ultimo, encima de las CPUs
	for (Coche* c : coches)
	{
		// Mundo -> mapa (0..1) -> zona del minimapa (0..1)
		int x, y;
		c->body->GetPosition(x, y);
		float u = ((x - MAP_RECT.x) / MAP_RECT.width - MINIMAP_AREA.x) / MINIMAP_AREA.width;
		float v = ((y - MAP_RECT.y) / MAP_RECT.height - MINIMAP_AREA.y) / MINIMAP_AREA.height;

		// Si el coche se sale de la zona, se queda en el borde
		u = std::min(std::max(u, 0.03f), 0.97f);
		v = std::min(std::max(v, 0.06f), 0.94f);

		// Mucho mas grande que a escala real: si no, no se veria
		Texture2D texture = c->GetTexture();
		Rectangle car_source = { 0.0f, 0.0f, (float)texture.width, (float)texture.height };
		Rectangle car_dest = { dest.x + u * dest.width, dest.y + v * dest.height, 25.0f, 16.0f };
		DrawTexturePro(texture, car_source, car_dest, Vector2{ 12.5f, 8.0f }, c->body->GetRotation() * RAD2DEG, WHITE);
	}
}

// Crea los coches en la parrilla y empieza la cuenta atras. Tambien sirve para volver a empezar
void ModuleGame::EmpezarCarrera()
{
	DestroyAllEntities();

	const float potencias[NUM_CPUS] = { 0.74f, 0.67f, 0.60f };
	const float carriles[NUM_CPUS] = { -60.0f, 70.0f, 0.0f };

	// Las CPUs usan las skins que no lleva el jugador
	int skin_cpu = 0;

	for (int i = 0; i <= NUM_CPUS; ++i)
	{
		bool es_cpu = i < NUM_CPUS;
		Vector2 p = PuestoParrilla(i);

		if (skin_cpu == skin)
			skin_cpu++;

		Coche* c = new Coche(App->physics, (int)p.x, (int)p.y, skins[es_cpu ? skin_cpu : skin]);
		c->es_cpu = es_cpu;
		if (es_cpu)
		{
			c->potencia = potencias[i];
			c->carril = carriles[i];
			skin_cpu++;
		}

		// Detras de la linea: recorrido negativo hasta cruzarla
		while (PuntoPista(c->recorrido).x > p.x)
			c->recorrido--;
		c->indice_pista = c->recorrido + CENTRO_SIZE;
		c->recorrido_anterior = c->recorrido;

		entities.push_back(c);
		coches.push_back(c);
		if (!es_cpu)
			coche = c;
	}

	opcion = OPCION_EMPEZAR;
	estado = SEMAFORO;
	cuenta_atras.Start();
}

void ModuleGame::UpdateCarrera()
{
	if (estado == SEMAFORO && cuenta_atras.ReadSec() >= CUENTA_ATRAS)
	{
		estado = CARRERA;
		temporizador.Start();
		for (Coche* c : coches)
		{
			c->en_marcha = true;
		}
	}

	if (estado != CARRERA)
		return;

	for (Coche* c : coches)
	{
		c->en_hierba = TocaHierba(c->body);
		for (PadAceleracion* p : pads)
		{
			p->Check(c);
		}

		c->ActualizarRecorrido();

		// Vuelta completa: guarda lo que ha tardado
		int hechas = (int)c->vueltas.size();
		if (hechas < VUELTAS && c->recorrido >= CENTRO_SIZE * (hechas + 1))
		{
			double time = temporizador.ReadSec();
			for (double vuelta : c->vueltas)
			{
				time -= vuelta;
			}
			c->vueltas.push_back(time);
		}
	}

	if (coche != nullptr && (int)coche->vueltas.size() == VUELTAS)
	{
		posicion_final = Posicion();
		estado = RESULTADOS;
	}
}

// Puesto del jugador: 1 si nadie ha recorrido mas que el
int ModuleGame::Posicion() const
{
	int position = 1;
	for (const Coche* c : coches)
	{
		if (c != coche && c->recorrido > coche->recorrido)
			position++;
	}
	return position;
}

// Vuelta, posicion y semaforo. En coordenadas de pantalla
void ModuleGame::DrawCarrera()
{
	if (coche == nullptr)
		return;

	DrawText(TextFormat("Vuelta: %d/%d", std::min((int)coche->vueltas.size() + 1, VUELTAS), VUELTAS), 10, 70, 20, WHITE);
	DrawText(TextFormat("Posicion: %d/%d", Posicion(), (int)coches.size()), 10, 100, 20, WHITE);

	double time = (estado == SEMAFORO) ? cuenta_atras.ReadSec() : CUENTA_ATRAS + temporizador.ReadSec();

	// El verde se ve un segundo y el semaforo desaparece
	if (time >= CUENTA_ATRAS + 1.0)
		return;

	int numero = CUENTA_ATRAS - (int)time; // 3, 2, 1 y 0 en verde

	const int x = SCREEN_WIDTH / 2;
	const int y = 60;
	DrawRectangleRounded(Rectangle{ x - 190.0f, (float)y, 380.0f, 130.0f }, 0.3f, 8, BLACK);

	// 3: una luz roja, 2: dos, 1: las tres. Verde: todas
	for (int i = 0; i < 3; ++i)
	{
		Color light = Color{ 50, 50, 50, 255 };
		if (numero == 0) light = GREEN;
		else if (i <= CUENTA_ATRAS - numero) light = RED;
		DrawCircle(x - 120 + i * 120, y + 65, 48, light);
	}

	DrawTextCentrado(numero > 0 ? TextFormat("%d", numero) : "YA!", y + 150, 120, numero > 0 ? WHITE : GREEN);
}

// Pantalla final: tiempos y menu
update_status ModuleGame::UpdateResultados()
{
	ClearBackground(BLACK);

	DrawTextCentrado("CARRERA TERMINADA", 110, 70, WHITE);
	DrawTextCentrado(TextFormat("Posicion: %d/%d", posicion_final, (int)coches.size()), 220, 40, WHITE);

	double best = coche->vueltas[0];
	double total = 0.0;
	for (int i = 0; i < VUELTAS; ++i)
	{
		best = std::min(best, coche->vueltas[i]);
		total += coche->vueltas[i];
		DrawTextCentrado(TextFormat("Vuelta %d:  %s", i + 1, TextoTiempo(coche->vueltas[i])), 330 + i * 60, 40, WHITE);
	}
	DrawTextCentrado(TextFormat("Vuelta mas rapida:  %s", TextoTiempo(best)), 550, 40, WHITE);
	DrawTextCentrado(TextFormat("Total:  %s", TextoTiempo(total)), 610, 40, WHITE);

	// Menu: flechas o W/S y ENTER, o el raton. Izquierda y derecha cambian de coche
	const int NUM_OPCIONES = 3;
	if (IsKeyPressed(KEY_DOWN) || IsKeyPressed(KEY_S)) opcion = (opcion + 1) % NUM_OPCIONES;
	if (IsKeyPressed(KEY_UP) || IsKeyPressed(KEY_W)) opcion = (opcion + NUM_OPCIONES - 1) % NUM_OPCIONES;

	int cambio = 0;
	if (IsKeyPressed(KEY_RIGHT) || IsKeyPressed(KEY_D)) cambio = 1;
	if (IsKeyPressed(KEY_LEFT) || IsKeyPressed(KEY_A)) cambio = -1;
	if (cambio != 0) opcion = OPCION_COCHE;

	bool accept = IsKeyPressed(KEY_ENTER);
	const char* options[NUM_OPCIONES] = { "Volver a empezar", "<                    >", "Salir" };
	Vector2 mouse = GetMousePosition();
	Vector2 mouse_move = GetMouseDelta();

	for (int i = 0; i < NUM_OPCIONES; ++i)
	{
		Rectangle button = { SCREEN_WIDTH / 2 - 250.0f, 720.0f + i * 105.0f, 500.0f, 85.0f };
		if (CheckCollisionPointRec(mouse, button))
		{
			if (mouse_move.x != 0.0f || mouse_move.y != 0.0f)
				opcion = i;
			if (IsMouseButtonPressed(MOUSE_BUTTON_LEFT))
			{
				opcion = i;
				// En el selector, la mitad izquierda va hacia atras
				if (i == OPCION_COCHE && mouse.x < SCREEN_WIDTH / 2) cambio = -1;
				else accept = true;
			}
		}
		DrawTextCentrado(options[i], (int)button.y + 22, 40, WHITE);
		if (opcion == i)
			DrawRectangleLinesEx(button, 3.0f, WHITE);
	}

	if (accept && opcion == OPCION_COCHE)
		cambio = 1;

	skin = (skin + cambio + NUM_SKINS) % NUM_SKINS;

	Texture2D texture = skins[skin];
	Rectangle source = { 0.0f, 0.0f, (float)texture.width, (float)texture.height };
	Rectangle dest = { SCREEN_WIDTH / 2 - texture.width * 2.0f, 825.0f + 42.5f - texture.height * 2.0f, texture.width * 4.0f, texture.height * 4.0f };
	DrawTexturePro(texture, source, dest, Vector2{ 0.0f, 0.0f }, 0.0f, WHITE);
	DrawText("Cambiar coche:", SCREEN_WIDTH / 2 - 270 - MeasureText("Cambiar coche:", 30), 852, 30, WHITE);

	if (accept && opcion == OPCION_SALIR)
		return UPDATE_STOP;
	if (accept && opcion == OPCION_EMPEZAR)
		EmpezarCarrera();

	return UPDATE_CONTINUE;
}

// Parrilla de salida: una marca blanca delante de cada puesto
void ModuleGame::DrawParrilla()
{
	for (int i = 0; i <= NUM_CPUS; ++i)
	{
		Vector2 p = PuestoParrilla(i);
		DrawRectangleRec(Rectangle{ p.x + 36.0f, p.y - 34.0f, 6.0f, 68.0f }, WHITE);
		DrawRectangleRec(Rectangle{ p.x - 4.0f, p.y - 34.0f, 40.0f, 6.0f }, WHITE);
		DrawRectangleRec(Rectangle{ p.x - 4.0f, p.y + 28.0f, 40.0f, 6.0f }, WHITE);
	}
}

// Circles play bonus_fx when they collide. Balls of the same colour merge
void ModuleGame::OnCollision(PhysBody* bodyA, PhysBody* bodyB)
{
	// Bodies that touch the sensor are destroyed
	if (bodyA == sensor)
	{
		// Never destroy bodies inside a collision callback: the world is locked
		// Keep them in a list and destroy them in Update()
		if (bodyB != NULL && std::find(bodies_to_destroy.begin(), bodies_to_destroy.end(), bodyB) == bodies_to_destroy.end())
			bodies_to_destroy.push_back(bodyB);
		return;
	}

	if (bodyB == sensor)
		return;

	// TODO 2: Two balls of the same colour touched: keep them, merge them in Update()
	// Never create or destroy bodies here: the world is locked
	// Each contact arrives twice, (A, B) and (B, A): add the pair only once
	Ball* a = FindBall(bodyA);
	if (a != NULL)
	{
		Ball* b = FindBall(bodyB);
		if (b != NULL && a->color == b->color && !IsMerging(a) && !IsMerging(b))
			balls_to_merge.push_back(std::make_pair(a, b));
		return;
	}

	App->audio->PlayFx(bonus_fx);
}

void ModuleGame::DestroyEntity(PhysicEntity* entity)
{
	entities.erase(std::find(entities.begin(), entities.end(), entity));
	App->physics->DestroyBody(entity->body);
	delete entity;
}

void ModuleGame::DestroyBall(Ball* ball)
{
	balls.erase(std::find(balls.begin(), balls.end(), ball));
	App->physics->DestroyBody(ball->body);
	delete ball;
}

Ball* ModuleGame::FindBall(PhysBody* pbody)
{
	for (Ball* ball : balls)
	{
		if (ball->body == pbody)
			return ball;
	}
	return NULL;
}

// True if the ball is already in a pair to merge
bool ModuleGame::IsMerging(Ball* ball)
{
	for (const std::pair<Ball*, Ball*>& pair : balls_to_merge)
	{
		if (pair.first == ball || pair.second == ball)
			return true;
	}
	return false;
}

void ModuleGame::DestroyAllEntities()
{
	for (PhysicEntity* entity : entities)
	{
		App->physics->DestroyBody(entity->body);
		delete entity;
	}
	entities.clear();
	coches.clear();
	coche = nullptr;

	for (Ball* ball : balls)
	{
		App->physics->DestroyBody(ball->body);
		delete ball;
	}
	balls.clear();

	bodies_to_destroy.clear();
	balls_to_merge.clear();
}
